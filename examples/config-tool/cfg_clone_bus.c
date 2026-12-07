/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_bus.c
 * This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
 * File author: LouD
 *
 * Copyright (c) 2026 LouD
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 2.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "cfg_clone_bus.h"

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* Executor state of one run */
typedef struct Run {
  const CloneBusOps *ops;
  void *ctx;
  CloneBusOpts opts;
  CloneBusResult *res;
  int last_valid;  /* The last read returned a value */
  int last_val;    /* That value, CLONE_BUS_READ_NODATA in a dry run */
} Run;

static int valid_base(uint8_t base)
{
  return base == 0x00 || base == 0x20 || base == 0x40 || base == 0x60;
}

void cfg_clone_bus_opts_default(CloneBusOpts *opts)
{
  if (opts == NULL) return;
  memset(opts, 0, sizeof *opts);
  opts->ms_margin = CLONE_BUS_MS_MARGIN;
}

/* Plan validation */

static const char * const block_names[] = { "enter", "body", "exit" };

static int validate_block(const CloneStep *steps, size_t n, const char *name, char *err, size_t cap)
{
  size_t i;
  if (n > 0 && steps == NULL) {
    if (err != NULL) snprintf(err, cap, "%s block has no steps", name);
    return -1;
  }
  for (i = 0; i < n; i++) {
    const CloneStep *s = &steps[i];
    const char *bad = NULL;
    switch (s->type) {
      case CLONE_STEP_W:
        if (s->off > 0x1F) bad = "write offset outside 0..$1F";
        else if (s->n > 0xFFFF) bad = "write cycles outside 0..65535";
        break;
      case CLONE_STEP_R:
        if (s->off > 0x1F) bad = "read offset outside 0..$1F";
        else if (s->n > 0xFFFF) bad = "read cycles outside 0..65535";
        break;
      case CLONE_STEP_CYC:
        if (s->n > 0xFFFF) bad = "delay outside 0..65535";
        break;
      case CLONE_STEP_MS:
        break;
      case CLONE_STEP_EXPECT:
        if (i == 0 || steps[i - 1].type != CLONE_STEP_R) bad = "expect without a read";
        break;
      default:
        bad = "unknown step";
        break;
    }
    if (bad != NULL) {
      if (err != NULL) snprintf(err, cap, "%s step %u: %s", name, (unsigned)i, bad);
      return -1;
    }
  }
  return 0;
}

int cfg_clone_validate_plan(const CloneBusPlan *plan, char *err, size_t cap)
{
  if (err != NULL && cap > 0) err[0] = '\0';
  if (plan == NULL) {
    if (err != NULL) snprintf(err, cap, "no plan");
    return -1;
  }
  if (validate_block(plan->enter, plan->n_enter, block_names[0], err, cap) != 0) return -1;
  if (validate_block(plan->body, plan->n_body, block_names[1], err, cap) != 0) return -1;
  if (validate_block(plan->exit, plan->n_exit, block_names[2], err, cap) != 0) return -1;
  return 0;
}

/* Executor */

/**
 * @brief: Store a block's first error, the first EXIT error goes to exit_error.
 *
 */
static void fail(Run *r, int stage, size_t step, const char *fmt, ...)
{
  char text[CLONE_BUS_ERR_LEN];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(text, sizeof text, fmt, ap);
  va_end(ap);
  r->res->ok = 0;
  if (stage == CLONE_STAGE_EXIT && r->res->exit_error[0] == '\0') {
    memcpy(r->res->exit_error, text, sizeof text);
  }
  if (r->res->error[0] == '\0') {
    memcpy(r->res->error, text, sizeof text);
    r->res->stage = stage;
    r->res->step = (int)step;
  }
}

static void note(Run *r, const char *text)
{
  if (r->ops->note != NULL) r->ops->note(r->ctx, text);
}

/**
 * @brief: Send the pending write items as one packet.
 *
 */
static int emit_writes(Run *r, CloneBusItem *items, size_t *count, int stage, size_t step)
{
  size_t n = *count;
  *count = 0;
  if (n == 0) return 0;
  if (r->ops->write_batch(r->ctx, items, n) < 0) {
    fail(r, stage, step, "write failed at $%02X", items[0].addr);
    return -1;
  }
  return 0;
}

static int step_read(Run *r, const CloneStep *s, int stage, size_t i)
{
  uint8_t addr = (uint8_t)(r->opts.base + s->off);
  int v;
  r->last_valid = 0;
  if (r->ops->flush(r->ctx) < 0) {
    fail(r, stage, i, "flush failed before read at $%02X", addr);
    return -1;
  }
  v = r->ops->read(r->ctx, addr, (uint16_t)s->n);
  if (v == CLONE_BUS_READ_NODATA && r->opts.dry_run) {
    r->last_valid = 1;
    r->last_val = CLONE_BUS_READ_NODATA;
    return 0;
  }
  if (v == CLONE_BUS_READ_TIMEOUT) {
    fail(r, stage, i, "read timeout at $%02X", addr);
    return -1;
  }
  if (v < 0 || v > 0xFF) {
    fail(r, stage, i, "read error at $%02X", addr);
    return -1;
  }
  if (r->res->n_reads >= CLONE_BUS_MAX_READS) {
    fail(r, stage, i, "too many reads at $%02X", addr);
    return -1;
  }
  r->res->reads[r->res->n_reads++] = (uint8_t)v;
  r->last_valid = 1;
  r->last_val = v;
  return 0;
}

static int step_expect(Run *r, const CloneStep *s, int stage, size_t i)
{
  char text[16];
  snprintf(text, sizeof text, "EXPECT %02X", s->val);
  note(r, text);
  if (!r->last_valid) return 0;  /* The read failed and is already reported */
  if (r->opts.dry_run || r->last_val == (int)s->val) return 0;
  fail(r, stage, i, "expect failed: read $%02X, wanted $%02X", (unsigned)r->last_val, s->val);
  return -1;
}

/**
 * @brief: Run one block. ENTER and BODY stop at the first failure, EXIT goes on.
 *
 * @return: 0 when every step ran clean, else -1
 */
static int run_block(Run *r, const CloneStep *steps, size_t n, int stage)
{
  CloneBusItem items[CLONE_BUS_MAX_BATCH];
  size_t np = 0;
  size_t i;
  int is_exit = (stage == CLONE_STAGE_EXIT);
  int rc = 0;
  if (n == 0) return 0;
  note(r, stage == CLONE_STAGE_ENTER ? "# enter" : stage == CLONE_STAGE_BODY ? "# body" : "# exit");
  r->last_valid = 0;
  for (i = 0; i < n; i++) {
    const CloneStep *s = &steps[i];
    int bad = 0;
    if (!is_exit && r->opts.cancel != NULL && *r->opts.cancel) {
      fail(r, stage, i, "interrupted");
      return -1;
    }
    if (s->type == CLONE_STEP_W) {
      items[np].addr = (uint8_t)(r->opts.base + s->off);
      items[np].val = s->val;
      items[np].cycles = (uint16_t)s->n;
      np++;
      if (np == CLONE_BUS_MAX_BATCH) bad = (emit_writes(r, items, &np, stage, i) != 0);
    } else {
      if (emit_writes(r, items, &np, stage, i) != 0) {
        if (!is_exit) return -1;
        rc = -1;
      }
      if (s->type == CLONE_STEP_R) {
        bad = (step_read(r, s, stage, i) != 0);
      } else if (s->type == CLONE_STEP_CYC) {
        if (r->ops->delay_cycles(r->ctx, (uint16_t)s->n) < 0) {
          fail(r, stage, i, "delay failed");
          bad = 1;
        }
      } else if (s->type == CLONE_STEP_MS) {
        if (r->ops->flush(r->ctx) < 0) {
          fail(r, stage, i, "flush failed before sleep");
          bad = 1;
        } else if (r->ops->sleep_ms(r->ctx, s->n + r->opts.ms_margin) < 0) {
          fail(r, stage, i, "sleep failed");
          bad = 1;
        }
      } else {
        bad = (step_expect(r, s, stage, i) != 0);
      }
    }
    if (bad) {
      rc = -1;
      if (!is_exit) return -1;
    }
  }
  if (emit_writes(r, items, &np, stage, n) != 0) rc = -1;
  return rc;
}

int cfg_clone_run_plan(const CloneBusOps *ops, void *ctx, const CloneBusPlan *plan,
                       const CloneBusOpts *opts, CloneBusResult *res)
{
  Run r;
  char err[CLONE_BUS_ERR_LEN];
  if (res == NULL) return 0;
  memset(res, 0, sizeof *res);
  res->step = -1;
  memset(&r, 0, sizeof r);
  r.ops = ops;
  r.ctx = ctx;
  r.res = res;
  if (opts != NULL) r.opts = *opts;
  else cfg_clone_bus_opts_default(&r.opts);

  if (ops == NULL || ops->write_batch == NULL || ops->read == NULL || ops->delay_cycles == NULL
      || ops->sleep_ms == NULL || ops->flush == NULL) {
    res->stage = CLONE_STAGE_SETUP;
    snprintf(res->error, sizeof res->error, "bus ops are incomplete");
    return 0;
  }
  if (!valid_base(r.opts.base)) {
    res->stage = CLONE_STAGE_SETUP;
    snprintf(res->error, sizeof res->error, "bad chip base $%02X", r.opts.base);
    return 0;
  }
  if (cfg_clone_validate_plan(plan, err, sizeof err) != 0) {
    res->stage = CLONE_STAGE_SETUP;
    memcpy(res->error, err, sizeof err);
    return 0;
  }

  res->ok = 1;
  if (run_block(&r, plan->enter, plan->n_enter, CLONE_STAGE_ENTER) == 0) {
    (void)run_block(&r, plan->body, plan->n_body, CLONE_STAGE_BODY);
  }
  (void)run_block(&r, plan->exit, plan->n_exit, CLONE_STAGE_EXIT);
  if (ops->flush(ctx) < 0) fail(&r, CLONE_STAGE_EXIT, plan->n_exit, "final flush failed");
  return res->ok;
}

/* Frame encoders */

size_t cfg_clone_encode_writes(const CloneBusItem *items, size_t count, uint8_t *out, size_t cap)
{
  size_t i;
  size_t len;
  if (items == NULL || out == NULL || count == 0 || count > CLONE_BUS_MAX_BATCH) return 0;
  if (count == 1) {
    if (items[0].cycles == CLONE_BUS_PLAIN_CYCLES) {
      if (cap < 3) return 0;
      out[0] = (uint8_t)(WRITE << 6);
      out[1] = items[0].addr;
      out[2] = items[0].val;
      return 3;
    }
    if (cap < 5) return 0;
    out[0] = (uint8_t)(CYCLED_WRITE << 6);
    out[1] = items[0].addr;
    out[2] = items[0].val;
    out[3] = (uint8_t)(items[0].cycles >> 8);
    out[4] = (uint8_t)(items[0].cycles & 0xFF);
    return 5;
  }
  len = 1 + 4 * count;
  if (cap < len) return 0;
  out[0] = (uint8_t)((CYCLED_WRITE << 6) | (4 * count));
  for (i = 0; i < count; i++) {
    out[1 + 4 * i] = items[i].addr;
    out[2 + 4 * i] = items[i].val;
    out[3 + 4 * i] = (uint8_t)(items[i].cycles >> 8);
    out[4 + 4 * i] = (uint8_t)(items[i].cycles & 0xFF);
  }
  return len;
}

size_t cfg_clone_encode_read(uint8_t addr, uint8_t *out)
{
  out[0] = (uint8_t)(READ << 6);
  out[1] = addr;
  out[2] = 0;
  return 3;
}

size_t cfg_clone_encode_delay(uint16_t cycles, uint8_t *out)
{
  out[0] = (uint8_t)((COMMAND << 6) | DELAY_CYCLES);
  out[1] = (uint8_t)(cycles >> 8);
  out[2] = (uint8_t)(cycles & 0xFF);
  return 3;
}

/* Dry-run recorder */

static void rec_put(CloneRecorder *rec, const char *fmt, ...)
{
  va_list ap;
  int n;
  size_t room;
  if (rec->buf == NULL || rec->cap == 0) return;
  room = rec->cap - rec->len;
  va_start(ap, fmt);
  n = vsnprintf(rec->buf + rec->len, room, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n >= room) {
    rec->len = rec->cap - 1;
    rec->truncated = 1;
  } else {
    rec->len += (size_t)n;
  }
}

void cfg_clone_recorder_init(CloneRecorder *rec, char *buf, size_t cap, uint8_t base)
{
  memset(rec, 0, sizeof *rec);
  rec->buf = buf;
  rec->cap = cap;
  rec->base = base;
  rec->read_value = CLONE_BUS_READ_NODATA;
  if (buf != NULL && cap > 0) buf[0] = '\0';
}

static int rec_write_batch(void *ctx, const CloneBusItem *items, size_t count)
{
  CloneRecorder *rec = ctx;
  size_t i;
  rec_put(rec, "PACKET %u\n", (unsigned)count);
  for (i = 0; i < count; i++) {
    rec_put(rec, "  %02X:%02X c%u\n", (unsigned)(uint8_t)(items[i].addr - rec->base),
            items[i].val, items[i].cycles);
  }
  return 0;
}

static int rec_read(void *ctx, uint8_t addr, uint16_t cycles)
{
  CloneRecorder *rec = ctx;
  rec_put(rec, "READ %02X c%u\n", (unsigned)(uint8_t)(addr - rec->base), cycles);
  return rec->read_value;
}

static int rec_delay(void *ctx, uint16_t cycles)
{
  rec_put(ctx, "DELAY %u\n", cycles);
  return 0;
}

static int rec_sleep(void *ctx, uint32_t ms)
{
  rec_put(ctx, "SLEEP %lu ms\n", (unsigned long)ms);
  return 0;
}

static int rec_flush(void *ctx)
{
  rec_put(ctx, "FLUSH\n");
  return 0;
}

static void rec_note(void *ctx, const char *text)
{
  rec_put(ctx, "%s\n", text);
}

const CloneBusOps * cfg_clone_recorder_ops(void)
{
  static const CloneBusOps ops = {
    rec_write_batch, rec_read, rec_delay, rec_sleep, rec_flush, rec_note
  };
  return &ops;
}

size_t cfg_clone_dry_run(const CloneBusPlan *plan, uint8_t base, char *buf, size_t cap)
{
  CloneRecorder rec;
  CloneBusOpts opts;
  CloneBusResult res;
  cfg_clone_recorder_init(&rec, buf, cap, base);
  cfg_clone_bus_opts_default(&opts);
  opts.base = base;
  opts.dry_run = 1;
  if (!cfg_clone_run_plan(cfg_clone_recorder_ops(), &rec, plan, &opts, &res)
      && res.stage == CLONE_STAGE_SETUP) {
    rec_put(&rec, "REFUSED: %s\n", res.error);
  }
  return rec.len;
}

/* Safety gate */

int cfg_clone_chip_has_bus(uint8_t chip)
{
  switch (chip) {
    case CHIP_SKPICO:
    case CHIP_ARMSID:
    case CHIP_ARM2SID:
    case CHIP_FPGASID:
    case CHIP_PDSID:
    case CHIP_BACKSID:
    case CHIP_SIDEMU:
    case CHIP_TESID:
      return 1;
    default:
      return 0;
  }
}

CloneGateReason cfg_clone_gate(const CloneGateInput *in)
{
  if (in == NULL) return CLONE_GATE_BAD_KEY_CHIP;
  if (!cfg_clone_chip_has_bus(in->key_chip)) return CLONE_GATE_BAD_KEY_CHIP;
  if (in->caps_status != CLONE_OK) {
    if (in->caps_status == CLONE_ERR_NOT_CLONE) return CLONE_GATE_CAPS_NOT_CLONE;
    if (in->caps_status == CLONE_ERR_BUSY) return CLONE_GATE_CAPS_BUSY;
    return CLONE_GATE_CAPS_STATUS;
  }
  if (in->caps_chip == CHIP_REAL) return CLONE_GATE_REAL;
  if (in->caps_chip == CHIP_UNKNOWN) return CLONE_GATE_UNKNOWN;
  if (in->caps_chip == CHIP_REDIPSID) return CLONE_GATE_REDIPSID;
  if (!cfg_clone_chip_has_bus(in->caps_chip)) return CLONE_GATE_NO_BUS;
  if (!(in->caps_flags & CLONE_CAPF_SID_OK)) return CLONE_GATE_NO_SID_OK;
  if (in->caps_chip != in->key_chip) return CLONE_GATE_CHIP_MISMATCH;
  if (in->ack == CLONE_ACK_PENDING) return CLONE_GATE_ACK_PENDING;
  if (in->ack != CLONE_ACK_OK) return CLONE_GATE_ACK_UNKNOWN;
  if (in->mirrored) return CLONE_GATE_MIRRORED;
  if (!in->socket_enabled) return CLONE_GATE_SOCKET_DISABLED;
  if (in->sid != 1 && in->sid != 2) return CLONE_GATE_BAD_SID;
  if (in->sid == 2 && !in->dualsid) return CLONE_GATE_NO_DUALSID;
  return CLONE_GATE_OK;
}

const char * cfg_clone_gate_text(CloneGateReason reason)
{
  static const char * const texts[CLONE_GATE_COUNT] = {
    "ready",                                                         /* OK */
    "this key belongs to no clone chip with a bus config",           /* BAD_KEY_CHIP */
    "not a clone: the socket holds a real, unknown or unsupported chip", /* CAPS_NOT_CLONE */
    "board is busy: config awaits -ack, SID tests, reset or pause, or a heavy operation runs, retry later", /* CAPS_BUSY */
    "the board refused the clone capability query",                  /* CAPS_STATUS */
    "a real SID is installed, nothing is sent to it",                /* REAL */
    "the chip in this socket is not identified",                     /* UNKNOWN */
    "RedipSID has no bus configuration",                             /* REDIPSID */
    "the chip does not support this SID of the socket",              /* NO_SID_OK */
    "the chip in the socket is another chip than the key belongs to",/* CHIP_MISMATCH */
    "the board config is not acknowledged, the firmware drops raw bus access", /* ACK_PENDING */
    "the config acknowledge state is unknown or got no reply",       /* ACK_UNKNOWN */
    "socket two mirrors socket one, bus access is refused",          /* MIRRORED */
    "the socket is disabled",                                        /* SOCKET_DISABLED */
    "the SID number is not 1 or 2",                                  /* BAD_SID */
    "the socket is not in dual SID mode",                            /* NO_DUALSID */
    "the chip in this socket has no bus configuration",              /* NO_BUS */
  };
  if ((unsigned)reason >= ARRAY_LEN(texts)) return "unknown refusal";
  return texts[reason];
}
