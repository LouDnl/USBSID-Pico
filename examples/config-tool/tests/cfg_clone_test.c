/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_test.c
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

/*
 * Golden tests of the clone bus layer (executor, packing, frame encoders,
 * dry-run recorder, safety gate), of chip plans for PDsid, ARMSID,
 * ARM2SID, SIDEmu, SKPico, FPGASID and BackSID (keys, parsing, plans,
 * whitelist, type routing), and of FMOpl command arguments. A mock
 * bus replaces the board, USB adapter code is never linked or called.
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "cfg_clone_bus.h"
#include "cfg_clone_chips.h"
#include "cfg_clone_fmopl.h"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
  } while (0)

#define CHECK_STR(got, want) do { \
    checks++; \
    if (strcmp((got), (want)) != 0) { \
      failures++; \
      printf("FAIL %s:%d: text differs\n--- got ---\n%s\n--- want ---\n%s\n", \
             __FILE__, __LINE__, (got), (want)); \
    } \
  } while (0)

/* Mock bus: logs every op as one line, replays scripted reads */

#define MOCK_LOG 16384

typedef struct Mock {
  char log[MOCK_LOG];
  size_t len;
  int script[512];     /* Read values, CLONE_BUS_READ_* codes allowed */
  size_t n_script;
  size_t next;
  int write_calls;
  int fail_write_call;      /* write_batch call index that fails, -1 none */
  int cancel_after_batch;   /* Batch index that sets cancel, -1 none */
  volatile int cancel;
} Mock;

static void mock_put(Mock *m, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void mock_put(Mock *m, const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  if (m->len < MOCK_LOG - 1) {
    int n = vsnprintf(m->log + m->len, MOCK_LOG - m->len, fmt, ap);
    if (n > 0) m->len += (size_t)n;
  }
  va_end(ap);
}

static void mock_init(Mock *m)
{
  memset(m, 0, sizeof *m);
  m->fail_write_call = -1;
  m->cancel_after_batch = -1;
}

static void mock_reads(Mock *m, size_t n, const int *vals)
{
  size_t i;
  for (i = 0; i < n; i++) m->script[i] = vals[i];
  m->n_script = n;
}

static int m_write(void *ctx, const CloneBusItem *items, size_t count)
{
  Mock *m = ctx;
  size_t i;
  int idx = m->write_calls++;
  mock_put(m, "P%u", (unsigned)count);
  for (i = 0; i < count; i++) mock_put(m, " %02X:%02X@%u", items[i].addr, items[i].val, items[i].cycles);
  if (idx == m->fail_write_call) {
    mock_put(m, " !\n");
    return -1;
  }
  mock_put(m, "\n");
  if (idx == m->cancel_after_batch) m->cancel = 1;
  return 0;
}

static int m_read(void *ctx, uint8_t addr, uint16_t cycles)
{
  Mock *m = ctx;
  int v = (m->next < m->n_script) ? m->script[m->next] : 0;
  m->next++;
  if (v >= 0) mock_put(m, "R %02X@%u -> %02X\n", addr, cycles, v);
  else mock_put(m, "R %02X@%u -> ERR%d\n", addr, cycles, v);
  return v;
}

static int m_delay(void *ctx, uint16_t cycles)
{
  mock_put(ctx, "D%u\n", cycles);
  return 0;
}

static int m_sleep(void *ctx, uint32_t ms)
{
  mock_put(ctx, "S%lu\n", (unsigned long)ms);
  return 0;
}

static int m_flush(void *ctx)
{
  mock_put(ctx, "F\n");
  return 0;
}

static void m_note(void *ctx, const char *text)
{
  mock_put(ctx, "%s\n", text);
}

static const CloneBusOps mock_ops = { m_write, m_read, m_delay, m_sleep, m_flush, m_note };

/* Helpers */

static CloneBusPlan make_plan(const CloneStep *enter, size_t ne, const CloneStep *body, size_t nb,
                              const CloneStep *exit, size_t nx)
{
  CloneBusPlan p;
  p.enter = enter; p.n_enter = ne;
  p.body = body; p.n_body = nb;
  p.exit = exit; p.n_exit = nx;
  return p;
}

#define N(a) (sizeof(a) / sizeof((a)[0]))
#define BODY_ONLY(steps) make_plan(NULL, 0, (steps), N(steps), NULL, 0)

static int run(Mock *m, const CloneBusPlan *plan, uint8_t base, CloneBusResult *res)
{
  CloneBusOpts o;
  cfg_clone_bus_opts_default(&o);
  o.base = base;
  o.cancel = &m->cancel;
  return cfg_clone_run_plan(&mock_ops, m, plan, &o, res);
}

static int bytes_eq(const uint8_t *got, size_t got_len, const uint8_t *want, size_t want_len)
{
  return got_len == want_len && memcmp(got, want, want_len) == 0;
}

/* Frame encoders */

static void test_encoders(void)
{
  uint8_t out[CLONE_BUS_MAX_FRAME];
  size_t len;
  CloneBusItem it[16];
  size_t i;

  /* Spec example with B = $20: plain write, delay, plain write, delay, plain read */
  {
    static const uint8_t w1[] = { 0x00, 0x3D, 0x50 };
    static const uint8_t d4[] = { 0xC5, 0x00, 0x04 };
    static const uint8_t w2[] = { 0x00, 0x3E, 0x44 };
    static const uint8_t r1[] = { 0x40, 0x3E, 0x00 };
    CloneBusItem a = { 0x3D, 0x50, 6 };
    CloneBusItem b = { 0x3E, 0x44, 6 };
    len = cfg_clone_encode_writes(&a, 1, out, sizeof out);
    CHECK(bytes_eq(out, len, w1, sizeof w1));
    len = cfg_clone_encode_delay(4, out);
    CHECK(bytes_eq(out, len, d4, sizeof d4));
    len = cfg_clone_encode_writes(&b, 1, out, sizeof out);
    CHECK(bytes_eq(out, len, w2, sizeof w2));
    len = cfg_clone_encode_read(0x3E, out);
    CHECK(bytes_eq(out, len, r1, sizeof r1));
  }
  /* A lone write with other cycles is a single CYCLED_WRITE */
  {
    static const uint8_t want[] = { 0x80, 0x1E, 0x44, 0x00, 0x04 };
    CloneBusItem a = { 0x1E, 0x44, 4 };
    len = cfg_clone_encode_writes(&a, 1, out, sizeof out);
    CHECK(bytes_eq(out, len, want, sizeof want));
  }
  /* Cycles above 255 keep the high byte */
  {
    static const uint8_t want[] = { 0x80, 0x1E, 0x44, 0x01, 0x2C };
    CloneBusItem a = { 0x1E, 0x44, 300 };
    len = cfg_clone_encode_writes(&a, 1, out, sizeof out);
    CHECK(bytes_eq(out, len, want, sizeof want));
  }
  /* A batch always carries explicit cycles, a plain write becomes 00 06 */
  {
    static const uint8_t want[] = { 0x88, 0x1D, 0x50, 0x00, 0x06, 0x1E, 0x44, 0x00, 0x04 };
    CloneBusItem a[2] = { { 0x1D, 0x50, 6 }, { 0x1E, 0x44, 4 } };
    len = cfg_clone_encode_writes(a, 2, out, sizeof out);
    CHECK(bytes_eq(out, len, want, sizeof want));
  }
  /* The largest batch holds 15 items: header 0x80 | 60, 61 bytes */
  for (i = 0; i < 16; i++) { it[i].addr = (uint8_t)i; it[i].val = (uint8_t)(0xA0 + i); it[i].cycles = 6; }
  len = cfg_clone_encode_writes(it, 15, out, sizeof out);
  CHECK(len == 61);
  CHECK(out[0] == 0xBC);
  CHECK(out[1] == 0x00 && out[2] == 0xA0 && out[3] == 0x00 && out[4] == 0x06);
  CHECK(out[57] == 0x0E && out[58] == 0xAE && out[59] == 0x00 && out[60] == 0x06);
  /* 16 items, no items and a small buffer encode nothing */
  CHECK(cfg_clone_encode_writes(it, 16, out, sizeof out) == 0);
  CHECK(cfg_clone_encode_writes(it, 0, out, sizeof out) == 0);
  CHECK(cfg_clone_encode_writes(it, 15, out, 60) == 0);
  CHECK(cfg_clone_encode_writes(it, 2, out, 8) == 0);
  CHECK(cfg_clone_encode_writes(it, 1, out, 2) == 0);
}

/* Packing */

static void test_packing_limit(void)
{
  static CloneStep steps[31];
  Mock m;
  CloneBusResult res;
  CloneBusPlan p;
  size_t i;
  const char *want16 =
    "# body\n"
    "P15 00:A0@6 01:A1@6 02:A2@6 03:A3@6 04:A4@6 05:A5@6 06:A6@6 07:A7@6 08:A8@6 09:A9@6 0A:AA@6 0B:AB@6 0C:AC@6 0D:AD@6 0E:AE@6\n"
    "P1 0F:AF@6\n"
    "F\n";
  for (i = 0; i < 31; i++) {
    steps[i].type = CLONE_STEP_W;
    steps[i].off = (uint8_t)(i & 0x1F);
    steps[i].val = (uint8_t)(0xA0 + i);
    steps[i].n = 6;
  }
  /* 15 writes: one packet */
  mock_init(&m);
  p = make_plan(NULL, 0, steps, 15, NULL, 0);
  CHECK(run(&m, &p, 0x00, &res) == 1);
  CHECK(strstr(m.log, "P15 ") == m.log + strlen("# body\n"));
  CHECK(m.write_calls == 1);
  /* 16 writes: 15 + 1 */
  mock_init(&m);
  p = make_plan(NULL, 0, steps, 16, NULL, 0);
  CHECK(run(&m, &p, 0x00, &res) == 1);
  CHECK_STR(m.log, want16);
  /* 30 writes: 15 + 15, 31 writes: 15 + 15 + 1 */
  mock_init(&m);
  p = make_plan(NULL, 0, steps, 30, NULL, 0);
  CHECK(run(&m, &p, 0x00, &res) == 1);
  CHECK(m.write_calls == 2);
  mock_init(&m);
  p = make_plan(NULL, 0, steps, 31, NULL, 0);
  CHECK(run(&m, &p, 0x00, &res) == 1);
  CHECK(m.write_calls == 3);
  CHECK(strstr(m.log, "\nP1 ") != NULL);
  /* Blocks do not merge: 15 writes in enter and 1 in body are 2 packets */
  mock_init(&m);
  p = make_plan(steps, 15, steps, 1, NULL, 0);
  CHECK(run(&m, &p, 0x00, &res) == 1);
  CHECK(m.write_calls == 2);
}

static void test_boundaries(void)
{
  static const CloneStep body[] = {
    CLONE_W(0x1D, 0x50, 6), CLONE_W(0x1E, 0x44, 6), CLONE_R(0x1E, 6),
    CLONE_W(0x1F, 0x00, 6), CLONE_R(0x1E, 0), CLONE_R(0x1F, 0),
    CLONE_MS(10),
    CLONE_W(0x1D, 0x00, 6), CLONE_CYC(4), CLONE_W(0x1E, 0x00, 6),
  };
  static const int script[] = { 0x44, 0x01, 0x02 };
  const char *want =
    "# body\n"
    "P2 3D:50@6 3E:44@6\n"
    "F\n"
    "R 3E@6 -> 44\n"
    "P1 3F:00@6\n"
    "F\n"
    "R 3E@0 -> 01\n"
    "F\n"
    "R 3F@0 -> 02\n"
    "F\n"
    "S15\n"
    "P1 3D:00@6\n"
    "D4\n"
    "P1 3E:00@6\n"
    "F\n";
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = BODY_ONLY(body);
  CloneBusOpts o;
  mock_init(&m);
  mock_reads(&m, 3, script);
  CHECK(run(&m, &p, 0x20, &res) == 1);
  CHECK_STR(m.log, want);
  CHECK(res.ok == 1 && res.error[0] == '\0' && res.step == -1);
  CHECK(res.n_reads == 3 && res.reads[0] == 0x44 && res.reads[1] == 0x01 && res.reads[2] == 0x02);
  /* The sleep margin is an option, 0 sends nominal time */
  mock_init(&m);
  mock_reads(&m, 3, script);
  cfg_clone_bus_opts_default(&o);
  o.base = 0x20;
  o.ms_margin = 0;
  CHECK(cfg_clone_run_plan(&mock_ops, &m, &p, &o, &res) == 1);
  CHECK(strstr(m.log, "S10\n") != NULL);
}

/* Error paths */

static void test_expect_failure_runs_exit(void)
{
  static const CloneStep enter[] = {
    CLONE_W(0x1D, 0x50, 6), CLONE_R(0x1E, 6), CLONE_EXPECT(0x53),
  };
  static const CloneStep body[] = { CLONE_W(0x1C, 0x07, 6) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  const char *want =
    "# enter\n"
    "P1 1D:50@6\n"
    "F\n"
    "R 1E@6 -> 00\n"
    "EXPECT 53\n"
    "# exit\n"
    "P1 1D:00@6\n"
    "F\n";
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = make_plan(enter, N(enter), body, N(body), exit, N(exit));
  mock_init(&m);
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK_STR(m.log, want);
  CHECK(res.ok == 0 && res.stage == CLONE_STAGE_ENTER && res.step == 2);
  CHECK_STR(res.error, "expect failed: read $00, wanted $53");
  CHECK(res.exit_error[0] == '\0');
  CHECK(res.n_reads == 1);
}

static void test_body_failure_and_exit_failure(void)
{
  static const CloneStep body[] = { CLONE_W(0x1C, 0x07, 6), CLONE_R(0x1E, 6), CLONE_EXPECT(0x01) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = make_plan(NULL, 0, body, N(body), exit, N(exit));
  /* Exit write is the second packet and fails: body error stays first */
  mock_init(&m);
  m.fail_write_call = 1;
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK(res.stage == CLONE_STAGE_BODY);
  CHECK_STR(res.error, "expect failed: read $00, wanted $01");
  CHECK_STR(res.exit_error, "write failed at $1D");
  CHECK(strstr(m.log, "P1 1D:00@6 !\n") != NULL);
}

static void test_exit_failure_alone(void)
{
  static const CloneStep body[] = { CLONE_W(0x1C, 0x07, 6) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6), CLONE_CYC(4), CLONE_W(0x1E, 0x00, 6) };
  const char *want =
    "# body\n"
    "P1 1C:07@6\n"
    "# exit\n"
    "P1 1D:00@6 !\n"
    "D4\n"
    "P1 1E:00@6\n"
    "F\n";
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = make_plan(NULL, 0, body, N(body), exit, N(exit));
  mock_init(&m);
  m.fail_write_call = 1;
  CHECK(run(&m, &p, 0x00, &res) == 0);
  /* A failed EXIT step does not stop the remaining EXIT steps */
  CHECK_STR(m.log, want);
  CHECK(res.stage == CLONE_STAGE_EXIT);
  CHECK_STR(res.error, "write failed at $1D");
  CHECK_STR(res.exit_error, "write failed at $1D");
}

static void test_read_timeout(void)
{
  static const CloneStep body[] = { CLONE_W(0x1C, 0x07, 6), CLONE_R(0x1E, 6), CLONE_W(0x1C, 0x08, 6) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  static const int script[] = { CLONE_BUS_READ_TIMEOUT };
  const char *want =
    "# body\n"
    "P1 3C:07@6\n"
    "F\n"
    "R 3E@6 -> ERR-1\n"
    "# exit\n"
    "P1 3D:00@6\n"
    "F\n";
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = make_plan(NULL, 0, body, N(body), exit, N(exit));
  mock_init(&m);
  mock_reads(&m, 1, script);
  CHECK(run(&m, &p, 0x20, &res) == 0);
  CHECK_STR(m.log, want);
  CHECK(res.stage == CLONE_STAGE_BODY && res.step == 1);
  CHECK_STR(res.error, "read timeout at $3E");
  CHECK(res.n_reads == 0);
}

static void test_read_error_codes(void)
{
  static const CloneStep body[] = { CLONE_R(0x1E, 0) };
  static const int script[] = { CLONE_BUS_READ_ERROR };
  static const int nodata[] = { CLONE_BUS_READ_NODATA };
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = BODY_ONLY(body);
  mock_init(&m);
  mock_reads(&m, 1, script);
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK_STR(res.error, "read error at $1E");
  /* A no-data read is an error outside a dry run */
  mock_init(&m);
  mock_reads(&m, 1, nodata);
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK_STR(res.error, "read error at $1E");
}

static void test_exit_runs_after_failed_enter_write(void)
{
  static const CloneStep enter[] = { CLONE_W(0x1D, 0x50, 6) };
  static const CloneStep body[] = { CLONE_W(0x1C, 0x07, 6) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = make_plan(enter, N(enter), body, N(body), exit, N(exit));
  mock_init(&m);
  m.fail_write_call = 0;
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK(res.stage == CLONE_STAGE_ENTER);
  CHECK(strstr(m.log, "# body") == NULL);
  CHECK(strstr(m.log, "# exit\nP1 1D:00@6\n") != NULL);
}

static void test_cancel(void)
{
  static const CloneStep enter[] = { CLONE_W(0x1D, 0x50, 6), CLONE_CYC(4), CLONE_W(0x1E, 0x44, 6) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  const char *want =
    "# enter\n"
    "P1 1D:50@6\n"
    "D4\n"
    "# exit\n"
    "P1 1D:00@6\n"
    "F\n";
  Mock m;
  CloneBusResult res;
  CloneBusPlan p = make_plan(enter, N(enter), NULL, 0, exit, N(exit));
  mock_init(&m);
  m.cancel_after_batch = 0;
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK_STR(m.log, want);
  CHECK(res.stage == CLONE_STAGE_ENTER && res.step == 2);
  CHECK_STR(res.error, "interrupted");
}

static void test_too_many_reads(void)
{
  static CloneStep body[CLONE_BUS_MAX_READS + 1];
  Mock m;
  CloneBusResult res;
  CloneBusPlan p;
  size_t i;
  for (i = 0; i < N(body); i++) {
    body[i].type = CLONE_STEP_R;
    body[i].off = 0;
    body[i].val = 0;
    body[i].n = 0;
  }
  p = BODY_ONLY(body);
  mock_init(&m);
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK(res.n_reads == CLONE_BUS_MAX_READS);
  CHECK_STR(res.error, "too many reads at $00");
}

/* Setup refusals send nothing and skip EXIT */

static void test_setup_refusals(void)
{
  static const CloneStep ok_w[] = { CLONE_W(0x1D, 0x50, 6) };
  static const CloneStep bad_off[] = { CLONE_W(0x20, 0x50, 6) };
  static const CloneStep bad_cyc[] = { CLONE_W(0x1D, 0x50, 70000) };
  static const CloneStep bad_exp[] = { CLONE_W(0x1D, 0x50, 6), CLONE_EXPECT(1) };
  static const CloneStep lone_exp[] = { CLONE_EXPECT(1) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  Mock m;
  CloneBusResult res;
  CloneBusPlan p;
  CloneBusOpts o;
  char err[CLONE_BUS_ERR_LEN];
  CloneBusOps partial = mock_ops;

  mock_init(&m);
  p = make_plan(NULL, 0, ok_w, N(ok_w), exit, N(exit));
  CHECK(run(&m, &p, 0x10, &res) == 0);
  CHECK(res.stage == CLONE_STAGE_SETUP && m.len == 0);
  CHECK_STR(res.error, "bad chip base $10");

  p = make_plan(NULL, 0, bad_off, N(bad_off), exit, N(exit));
  CHECK(run(&m, &p, 0x00, &res) == 0);
  CHECK(res.stage == CLONE_STAGE_SETUP && m.len == 0);
  CHECK_STR(res.error, "body step 0: write offset outside 0..$1F");

  p = make_plan(NULL, 0, bad_cyc, N(bad_cyc), NULL, 0);
  CHECK(cfg_clone_validate_plan(&p, err, sizeof err) == -1);
  CHECK_STR(err, "body step 0: write cycles outside 0..65535");

  p = make_plan(NULL, 0, bad_exp, N(bad_exp), NULL, 0);
  CHECK(cfg_clone_validate_plan(&p, err, sizeof err) == -1);
  CHECK_STR(err, "body step 1: expect without a read");
  p = make_plan(lone_exp, N(lone_exp), NULL, 0, NULL, 0);
  CHECK(cfg_clone_validate_plan(&p, err, sizeof err) == -1);
  CHECK_STR(err, "enter step 0: expect without a read");
  p = make_plan(NULL, 0, ok_w, N(ok_w), NULL, 0);
  CHECK(cfg_clone_validate_plan(&p, err, sizeof err) == 0 && err[0] == '\0');
  CHECK(cfg_clone_validate_plan(NULL, err, sizeof err) == -1);

  /* A block with a count and no steps */
  p = make_plan(NULL, 3, NULL, 0, NULL, 0);
  CHECK(cfg_clone_validate_plan(&p, err, sizeof err) == -1);
  CHECK_STR(err, "enter block has no steps");

  /* Missing ops */
  partial.flush = NULL;
  p = make_plan(NULL, 0, ok_w, N(ok_w), NULL, 0);
  cfg_clone_bus_opts_default(&o);
  CHECK(cfg_clone_run_plan(&partial, &m, &p, &o, &res) == 0);
  CHECK_STR(res.error, "bus ops are incomplete");
  CHECK(cfg_clone_run_plan(NULL, &m, &p, &o, &res) == 0);
  CHECK(m.len == 0);
}

/* Dry run */

static void test_dry_run(void)
{
  static const CloneStep enter[] = {
    CLONE_W(0x1D, 0x50, 6), CLONE_CYC(4), CLONE_W(0x1E, 0x44, 6), CLONE_CYC(4),
    CLONE_R(0x1E, 6), CLONE_EXPECT(0x53),
  };
  static const CloneStep body[] = { CLONE_W(0x1C, 0x07, 6), CLONE_W(0x1B, 0x08, 4) };
  static const CloneStep exit[] = { CLONE_W(0x1D, 0x00, 6) };
  const char *want =
    "# enter\n"
    "PACKET 1\n"
    "  1D:50 c6\n"
    "DELAY 4\n"
    "PACKET 1\n"
    "  1E:44 c6\n"
    "DELAY 4\n"
    "FLUSH\n"
    "READ 1E c6\n"
    "EXPECT 53\n"
    "# body\n"
    "PACKET 2\n"
    "  1C:07 c6\n"
    "  1B:08 c4\n"
    "# exit\n"
    "PACKET 1\n"
    "  1D:00 c6\n"
    "FLUSH\n";
  static const CloneStep ms_body[] = { CLONE_W(0x00, 0xFF, 6), CLONE_MS(10) };
  const char *want_ms =
    "# body\n"
    "PACKET 1\n"
    "  00:FF c6\n"
    "FLUSH\n"
    "SLEEP 15 ms\n"
    "FLUSH\n";
  static const CloneStep bad[] = { CLONE_W(0x20, 0x00, 6) };
  char buf[1024];
  char small[20];
  CloneBusPlan p = make_plan(enter, N(enter), body, N(body), exit, N(exit));
  size_t len;

  len = cfg_clone_dry_run(&p, 0x20, buf, sizeof buf);
  CHECK_STR(buf, want);
  CHECK(len == strlen(want));

  p = BODY_ONLY(ms_body);
  len = cfg_clone_dry_run(&p, 0x40, buf, sizeof buf);
  CHECK_STR(buf, want_ms);

  p = BODY_ONLY(bad);
  cfg_clone_dry_run(&p, 0x00, buf, sizeof buf);
  CHECK_STR(buf, "REFUSED: body step 0: write offset outside 0..$1F\n");

  /* Output that does not fit is cut and stays NUL terminated */
  p = make_plan(enter, N(enter), body, N(body), exit, N(exit));
  len = cfg_clone_dry_run(&p, 0x20, small, sizeof small);
  CHECK(len == sizeof small - 1);
  CHECK(small[sizeof small - 1] == '\0');
  CHECK(strncmp(small, want, sizeof small - 1) == 0);
  CHECK(cfg_clone_dry_run(&p, 0x20, NULL, 0) == 0);
}

/* Gate */

static CloneGateInput good_gate(void)
{
  CloneGateInput g;
  memset(&g, 0, sizeof g);
  g.key_chip = CHIP_PDSID;
  g.caps_status = CLONE_OK;
  g.caps_chip = CHIP_PDSID;
  g.caps_flags = CLONE_CAPF_SID_OK | CLONE_CAPF_SET_TYPE;
  g.ack = CLONE_ACK_OK;
  g.mirrored = 0;
  g.socket_enabled = 1;
  g.sid = 1;
  g.dualsid = 0;
  return g;
}

static void test_gate(void)
{
  CloneGateInput g;
  int r;
  const char *seen[CLONE_GATE_COUNT];
  int i, j;

  g = good_gate();
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_OK);
  CHECK_STR(cfg_clone_gate_text(CLONE_GATE_OK), "ready");

  /* Every clone chip with a bus config passes when the caps chip matches */
  {
    static const uint8_t chips[] = { CHIP_SKPICO, CHIP_ARMSID, CHIP_ARM2SID, CHIP_FPGASID,
                                     CHIP_PDSID, CHIP_BACKSID, CHIP_SIDEMU, CHIP_TESID };
    for (i = 0; i < (int)N(chips); i++) {
      g = good_gate();
      g.key_chip = chips[i];
      g.caps_chip = chips[i];
      CHECK(cfg_clone_gate(&g) == CLONE_GATE_OK);
    }
  }
  /* SID 2 needs dual SID */
  g = good_gate(); g.sid = 2; g.dualsid = 1;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_OK);

  /* Key chips without a bus config */
  g = good_gate(); g.key_chip = CHIP_REAL;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_BAD_KEY_CHIP);
  g = good_gate(); g.key_chip = CHIP_REDIPSID;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_BAD_KEY_CHIP);
  g = good_gate(); g.key_chip = CHIP_COUNT;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_BAD_KEY_CHIP);
  CHECK(cfg_clone_gate(NULL) == CLONE_GATE_BAD_KEY_CHIP);

  /* CLONE_CAPS status comes before everything else */
  g = good_gate(); g.caps_status = CLONE_ERR_NOT_CLONE; g.caps_chip = CHIP_REAL;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_CAPS_NOT_CLONE);
  g = good_gate(); g.caps_status = CLONE_ERR_BUSY;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_CAPS_BUSY);
  g = good_gate(); g.caps_status = CLONE_ERR_NO_SOCKET;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_CAPS_STATUS);
  g = good_gate(); g.caps_status = CLONE_ERR_IO;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_CAPS_STATUS);

  /* Chip of the board config */
  g = good_gate(); g.caps_chip = CHIP_REAL;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_REAL);
  g = good_gate(); g.caps_chip = CHIP_UNKNOWN;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_UNKNOWN);
  g = good_gate(); g.caps_chip = CHIP_REDIPSID;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_REDIPSID);
  g = good_gate(); g.caps_chip = CHIP_TESID + 1;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_NO_BUS);
  g = good_gate(); g.caps_flags = CLONE_CAPF_SET_TYPE;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_NO_SID_OK);
  g = good_gate(); g.caps_chip = CHIP_ARMSID;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_CHIP_MISMATCH);

  /* Acknowledge state: only a reply of 0 passes */
  g = good_gate(); g.ack = CLONE_ACK_PENDING;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_ACK_PENDING);
  g = good_gate(); g.ack = CLONE_ACK_UNKNOWN;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_ACK_UNKNOWN);
  g = good_gate(); g.ack = CLONE_ACK_NOREPLY;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_ACK_UNKNOWN);

  /* Socket state */
  g = good_gate(); g.mirrored = 1;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_MIRRORED);
  g = good_gate(); g.socket_enabled = 0;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_SOCKET_DISABLED);
  g = good_gate(); g.sid = 0;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_BAD_SID);
  g = good_gate(); g.sid = 3;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_BAD_SID);
  g = good_gate(); g.sid = 2; g.dualsid = 0;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_NO_DUALSID);

  /* A zeroed input is refused */
  memset(&g, 0, sizeof g);
  r = cfg_clone_gate(&g);
  CHECK(r != CLONE_GATE_OK);

  /* Mirrored wins over a disabled socket, ack wins over mirrored */
  g = good_gate(); g.mirrored = 1; g.socket_enabled = 0;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_MIRRORED);
  g = good_gate(); g.mirrored = 1; g.ack = CLONE_ACK_PENDING;
  CHECK(cfg_clone_gate(&g) == CLONE_GATE_ACK_PENDING);

  /* Every reason has its own text */
  for (i = 0; i < CLONE_GATE_COUNT; i++) {
    seen[i] = cfg_clone_gate_text((CloneGateReason)i);
    CHECK(seen[i] != NULL && seen[i][0] != '\0');
    for (j = 0; j < i; j++) CHECK(strcmp(seen[i], seen[j]) != 0);
  }
  CHECK_STR(cfg_clone_gate_text((CloneGateReason)99), "unknown refusal");

  CHECK(cfg_clone_chip_has_bus(CHIP_SIDEMU) == 1);
  CHECK(cfg_clone_chip_has_bus(CHIP_REDIPSID) == 0);
  CHECK(cfg_clone_chip_has_bus(CHIP_REAL) == 0);
}

/* Chip plans: PDsid, ARMSID, ARM2SID, SIDEmu */

#define STEPS_EQ(got, n_got, want) steps_eq((got), (n_got), (want), N(want))

static int steps_eq(const CloneStep *a, size_t na, const CloneStep *b, size_t nb)
{
  size_t i;
  if (na != nb) return 0;
  for (i = 0; i < na; i++) {
    if (a[i].type != b[i].type || a[i].off != b[i].off || a[i].val != b[i].val || a[i].n != b[i].n) return 0;
  }
  return 1;
}

static const CloneKey * key_of(uint8_t chip, const char *name)
{
  const CloneKey *k = NULL;
  if (cfg_clone_key_find(chip, name, &k) != 0) return NULL;
  return k;
}

static int run_chip(Mock *m, const CloneChipPlan *cp, uint8_t base, CloneBusResult *res)
{
  CloneBusPlan view;
  cfg_clone_plan_view(cp, &view);
  return run(m, &view, base, res);
}

static int check_chip_plan(uint8_t chip, const CloneChipPlan *cp, char *err, size_t cap)
{
  CloneBusPlan view;
  cfg_clone_plan_view(cp, &view);
  return cfg_clone_check_plan(chip, &view, err, cap);
}

/** Build a read plan of the named keys */
static int read_plan(uint8_t chip, const char * const *names, size_t n, CloneChipPlan *cp)
{
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  char err[CLONE_CHIPS_ERR_LEN];
  size_t i;
  for (i = 0; i < n; i++) {
    keys[i] = key_of(chip, names[i]);
    if (keys[i] == NULL) return -1;
  }
  return cfg_clone_build_read(chip, keys, n, cp, err, sizeof err);
}

/** Build a write plan of KEY=VALUE texts on an image, returns 0 or the build error code */
static int write_plan(uint8_t chip, const char * const *args, size_t n, const CloneRaw *raw, CloneChipPlan *cp,
                      CloneSetPair *pairs, char *err, size_t cap)
{
  size_t i;
  for (i = 0; i < n; i++) {
    if (cfg_clone_parse_pair(chip, args[i], &pairs[i], err, cap) != 0) return -2;
  }
  return cfg_clone_build_write(chip, pairs, n, raw, cp, err, cap);
}

static void raw_put(CloneRaw *raw, uint8_t tag, uint8_t val)
{
  raw->val[tag] = val;
  raw->have[tag] = 1;
}

/** Return value of the first data write ($1f) of a SIDEmu write plan at offset */
static int se_written_byte(const CloneChipPlan *cp, uint8_t off)
{
  size_t i;
  for (i = 1; i + 2 < cp->n_body; i++) {
    if (cp->body[i].type == CLONE_STEP_W && cp->body[i].off == 0x1E && cp->body[i].val == off) {
      size_t j;
      for (j = i + 1; j < cp->n_body && j < i + 4; j++) {
        if (cp->body[j].type == CLONE_STEP_W && cp->body[j].off == 0x1F) return cp->body[j].val;
      }
    }
  }
  return -1;
}

static int se_write_count(const CloneChipPlan *cp)
{
  size_t i;
  int n = 0;
  for (i = 0; i < cp->n_body; i++) {
    if (cp->body[i].type == CLONE_STEP_W && cp->body[i].off == 0x1F) n++;
  }
  return n;
}

static void test_key_table(void)
{
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  const CloneKey *k = NULL;
  size_t i, n, total;
  const CloneKey *table = cfg_clone_key_table_get(&total);
  CHECK(cfg_clone_chip_keys(CHIP_PDSID, keys, CLONE_CHIPS_MAX_KEYS) == 2);
  CHECK(cfg_clone_chip_keys(CHIP_ARMSID, keys, CLONE_CHIPS_MAX_KEYS) == 6);
  CHECK(cfg_clone_chip_keys(CHIP_ARM2SID, keys, CLONE_CHIPS_MAX_KEYS) == 18);
  n = cfg_clone_chip_keys(CHIP_SIDEMU, keys, CLONE_CHIPS_MAX_KEYS);
  CHECK(n == 15);
  CHECK(total == 2 + 6 + 18 + 15 + 15 + 31 + 3 + 6);
  /* Only the four chips, every row is v1, every row has a label */
  for (i = 0; i < total; i++) {
    CHECK(cfg_clone_chip_supported(table[i].chip));
    CHECK(table[i].flags & CLONE_KEYF_V1);
    CHECK(table[i].label != NULL && table[i].name != NULL);
    if (table[i].kind == CLONE_KEY_ENUM || table[i].kind == CLONE_KEY_FLAG) CHECK(table[i].names != NULL);
    /* Raw writable keys have a register access, type keys are never raw writable */
    if (!(table[i].flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE))) CHECK(table[i].access != CLONE_ACC_NONE);
  }
  /* Type keys route to CLONE_SET_SIDTYPE */
  CHECK(key_of(CHIP_PDSID, "type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_ARMSID, "type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_ARM2SID, "type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_SIDEMU, "model")->flags & CLONE_KEYF_TYPE);
  CHECK(!(key_of(CHIP_SIDEMU, "osc1")->flags & CLONE_KEYF_TYPE));
  /* Read only keys */
  CHECK(key_of(CHIP_PDSID, "fw-version")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_ARMSID, "fw-version")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_SIDEMU, "output-bias")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_SIDEMU, "jp2-function")->flags & CLONE_KEYF_RO);
  CHECK(!(key_of(CHIP_SIDEMU, "leds")->flags & CLONE_KEYF_RO));
  /* Lookup: case, wrong chip, keys of later versions, paddle is out */
  CHECK(cfg_clone_key_find(CHIP_SIDEMU, "FILTER", &k) == 0 && k != NULL && !strcmp(k->name, "filter"));
  CHECK(cfg_clone_key_find(CHIP_ARMSID, "osc1", &k) == CLONE_KEY_UNKNOWN);
  CHECK(cfg_clone_key_find(CHIP_SIDEMU, "filter-6581-strength", &k) == CLONE_KEY_UNKNOWN);
  CHECK(cfg_clone_key_find(CHIP_PDSID, "paddle", &k) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_ARM2SID, "MAP3", &k) == 0 && k != NULL && !strcmp(k->name, "map3"));
  CHECK(cfg_clone_key_find(CHIP_ARMSID, "map3", &k) == CLONE_KEY_UNKNOWN);
  CHECK(cfg_clone_key_find(CHIP_ARM2SID, "audio-page", &k) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_SIDEMU, "custom1-cutoff-min", &k) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_SIDEMU, "cutoff-curve-offset", &k) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_SIDEMU, "nope", &k) == CLONE_KEY_UNKNOWN);
  CHECK(cfg_clone_key_find(CHIP_SKPICO, "type", &k) == CLONE_KEY_UNKNOWN);
  /* Chips */
  {
    uint8_t chip = 0;
    CHECK(cfg_clone_chip_from_name("ARM2SID", &chip) == 0 && chip == CHIP_ARM2SID);
    CHECK(cfg_clone_chip_from_name("sidemu", &chip) == 0 && chip == CHIP_SIDEMU);
    CHECK(cfg_clone_chip_from_name("skpico", &chip) == 0 && cfg_clone_chip_supported(chip));
    CHECK(cfg_clone_chip_from_name("redipsid", &chip) != 0);
    CHECK(cfg_clone_chip_from_name("real", &chip) != 0);
    CHECK(cfg_clone_chip_max_sid(CHIP_ARM2SID) == 2);
    CHECK(cfg_clone_chip_max_sid(CHIP_ARMSID) == 1 && cfg_clone_chip_max_sid(CHIP_PDSID) == 1);
    CHECK(cfg_clone_chip_max_sid(CHIP_SIDEMU) == 1 && cfg_clone_chip_max_sid(CHIP_FPGASID) == 2);
    CHECK(cfg_clone_chip_max_sid(CHIP_REDIPSID) == 0 && !cfg_clone_chip_supported(CHIP_REDIPSID));
  }
}

static void test_parse_pairs(void)
{
  CloneSetPair p[4];
  char err[CLONE_CHIPS_ERR_LEN];
  /* Names, numbers and case */
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc2=off", &p[0], err, sizeof err) == 0 && p[0].value == 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc2=ON", &p[0], err, sizeof err) == 0 && p[0].value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc2=1", &p[0], err, sizeof err) == 0 && p[0].value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "pot-smoothing-x=0x0F", &p[0], err, sizeof err) == 0 && p[0].value == 15);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "model=R5", &p[0], err, sizeof err) == 0 && p[0].value == 4);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "model=custom3", &p[0], err, sizeof err) == 0 && p[0].value == 7);
  CHECK(cfg_clone_parse_pair(CHIP_PDSID, "type=6581", &p[0], err, sizeof err) == 0 && p[0].value == 0);
  CHECK(cfg_clone_parse_pair(CHIP_PDSID, "type=8580", &p[0], err, sizeof err) == 0 && p[0].value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_ARMSID, "filter-6581-strength=extreme+", &p[0], err, sizeof err) == 0 && p[0].value == 14);
  CHECK(cfg_clone_parse_pair(CHIP_ARMSID, "filter-6581-strength=follin-", &p[0], err, sizeof err) == 0 && p[0].value == 0);
  /* A bare number is the index: 3 is 6khz, 3khz is index 6 */
  CHECK(cfg_clone_parse_pair(CHIP_ARM2SID, "filter-8580-central=3", &p[0], err, sizeof err) == 0 && p[0].value == 3);
  CHECK(cfg_clone_parse_pair(CHIP_ARM2SID, "filter-8580-central=3khz", &p[0], err, sizeof err) == 0 && p[0].value == 6);
  CHECK(cfg_clone_parse_pair(CHIP_ARM2SID, "filter-8580-central=12khz", &p[0], err, sizeof err) == 0 && p[0].value == 0);
  CHECK(cfg_clone_parse_pair(CHIP_ARM2SID, "filter-6581-lowest=215hz", &p[0], err, sizeof err) == 0 && p[0].value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_ARM2SID, "filter-8580-lowest=330hz", &p[0], err, sizeof err) == 0 && p[0].value == 6);
  /* Range errors */
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "pot-smoothing-x=16", &p[0], err, sizeof err) != 0 && strstr(err, "outside 0..15") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "pot-smoothing-y=-1", &p[0], err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc1=2", &p[0], err, sizeof err) != 0 && strstr(err, "index 2") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_ARMSID, "filter-6581-strength=15", &p[0], err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_ARMSID, "filter-6581-lowest=150", &p[0], err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "model=r9", &p[0], err, sizeof err) != 0 && strstr(err, "not a valid value") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "leds=", &p[0], err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "pot-smoothing-x=5x", &p[0], err, sizeof err) != 0);
  /* Malformed, unknown, read only, later, wrong chip */
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc1", &p[0], err, sizeof err) != 0 && strstr(err, "KEY=VALUE") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "=on", &p[0], err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "nope=1", &p[0], err, sizeof err) != 0 && strstr(err, "unknown key") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_PDSID, "fw-version=1", &p[0], err, sizeof err) != 0 && strstr(err, "read only") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "output-bias=1", &p[0], err, sizeof err) != 0 && strstr(err, "read only") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_PDSID, "paddle=atari", &p[0], err, sizeof err) != 0 && strstr(err, "not available") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "custom1-enabled=on", &p[0], err, sizeof err) != 0 && strstr(err, "not available") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_ARMSID, "osc1=on", &p[0], err, sizeof err) != 0);
  /* Duplicates and the key limit */
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc1=on", &p[0], err, sizeof err) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc1=off", &p[1], err, sizeof err) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_SIDEMU, "osc2=off", &p[2], err, sizeof err) == 0);
  CHECK(cfg_clone_check_pairs(p, 3, err, sizeof err) != 0 && strstr(err, "twice") != NULL);
  CHECK(cfg_clone_check_pairs(&p[1], 2, err, sizeof err) == 0);
}

static void test_value_roundtrip(void)
{
  /* Every value printed by get is valid input for set */
  size_t i, total;
  const CloneKey *table = cfg_clone_key_table_get(&total);
  char text[96], arg[160], err[CLONE_CHIPS_ERR_LEN];
  CloneSetPair pair;
  int32_t v;
  for (i = 0; i < total; i++) {
    const CloneKey *k = &table[i];
    if (k->flags & CLONE_KEYF_RO) continue;
    for (v = k->min; v <= k->max; v++) {
      if (cfg_clone_value_settable(k, v, err, sizeof err) != 0) continue;  /* Display only values */
      cfg_clone_key_format_value(k, v, text, sizeof text);
      snprintf(arg, sizeof arg, "%s=%s", k->name, text);
      if (cfg_clone_parse_pair(k->chip, arg, &pair, err, sizeof err) != 0 || pair.value != v || pair.key != k) {
        CHECK(0 && "round trip");
        printf("round trip failed for %s\n", arg);
      } else {
        checks++;
      }
    }
  }
  /* Display formats */
  cfg_clone_key_format_value(key_of(CHIP_PDSID, "fw-version"), 0x53, text, sizeof text);
  CHECK_STR(text, "$53 83");
  cfg_clone_key_format_value(key_of(CHIP_SIDEMU, "output-bias"), 0x1234, text, sizeof text);
  CHECK_STR(text, "$1234");
  cfg_clone_key_format_value(key_of(CHIP_ARMSID, "fw-version"), (2 << 8) | 5, text, sizeof text);
  CHECK_STR(text, "2.5");
  cfg_clone_key_format_value(key_of(CHIP_ARMSID, "filter-6581-strength"), -1, text, sizeof text);
  CHECK_STR(text, "unknown");
  cfg_clone_key_format_value(key_of(CHIP_SIDEMU, "pot-smoothing-x"), 9, text, sizeof text);
  CHECK_STR(text, "9");
}

static void test_decode_vectors(void)
{
  CloneRaw raw;
  int32_t v = 0;
  int item;
  /* Mask bit 0 */
  memset(&raw, 0, sizeof raw);
  raw_put(&raw, 0x1F, 0x00);
  CHECK(cfg_clone_key_decode(key_of(CHIP_PDSID, "type"), &raw, &v) == 0 && v == 0);
  raw_put(&raw, 0x1F, 0x01);
  CHECK(cfg_clone_key_decode(key_of(CHIP_PDSID, "type"), &raw, &v) == 0 && v == 1);
  raw_put(&raw, 0x1F, 0x03);
  CHECK(cfg_clone_key_decode(key_of(CHIP_PDSID, "type"), &raw, &v) == 0 && v == 1);
  /* A register that was not read */
  memset(&raw, 0, sizeof raw);
  CHECK(cfg_clone_key_decode(key_of(CHIP_PDSID, "type"), &raw, &v) != 0);
  /* ARM filter encodings */
  {
    static const struct { int item, value; uint8_t byte; } enc[] = {
      { 0, 0, 0x89 }, { 0, 7, 0x80 }, { 0, 14, 0x87 },
      { 1, 0, 0x9F }, { 1, 1, 0x90 }, { 1, 2, 0x91 },
      { 2, 0, 0xAD }, { 2, 3, 0xA0 }, { 2, 6, 0xA3 },
      { 3, 0, 0xBD }, { 3, 3, 0xB0 }, { 3, 6, 0xB3 },
    };
    size_t i;
    for (i = 0; i < N(enc); i++) CHECK(cfg_clone_arm_encode(enc[i].item, enc[i].value) == enc[i].byte);
  }
  /* ARM filter decode */
  CHECK(cfg_clone_arm_decode(0, 0x00, 0x00) == 7 && cfg_clone_arm_decode(1, 0x00, 0x00) == 1);
  CHECK(cfg_clone_arm_decode(2, 0x00, 0x00) == 3 && cfg_clone_arm_decode(3, 0x00, 0x00) == 3);
  CHECK(cfg_clone_arm_decode(0, 0x91, 0x00) == 0 && cfg_clone_arm_decode(1, 0x91, 0x00) == 2);
  CHECK(cfg_clone_arm_decode(2, 0x00, 0xDF) == 0 && cfg_clone_arm_decode(3, 0x00, 0xDF) == 2);
  CHECK(cfg_clone_arm_decode(0, 0xF0, 0x00) == 6 && cfg_clone_arm_decode(1, 0xF0, 0x00) == 1);
  /* Outside the key range: unknown */
  CHECK(cfg_clone_arm_decode(0, 0x80, 0x00) == -1);  /* (8 + 7) & 15 = 15 */
  CHECK(cfg_clone_arm_decode(1, 0x02, 0x00) == -1);  /* 3 */
  CHECK(cfg_clone_arm_decode(2, 0x00, 0x40) == -1);  /* 7 */
  CHECK(cfg_clone_arm_decode(3, 0x00, 0x07) == -1);  /* 10 */
  CHECK(cfg_clone_arm_decode(4, 0, 0) == -1);
  /* Every encoded value decodes to itself */
  for (item = 0; item < 4; item++) {
    static const int max[4] = { 14, 2, 6, 6 };
    int val;
    for (val = 0; val <= max[item]; val++) {
      uint8_t b = cfg_clone_arm_encode(item, val);
      uint8_t p = 0, q = 0;
      /* Item byte carries the value in its low nibble,
       * p and q hold it in their nibbles */
      if (item == 0) p = (uint8_t)((b & 0x0F) << 4);
      else if (item == 1) p = (uint8_t)(b & 0x0F);
      else if (item == 2) q = (uint8_t)((b & 0x0F) << 4);
      else q = (uint8_t)(b & 0x0F);
      CHECK(cfg_clone_arm_decode(item, p, q) == val);
    }
  }
  /* ARM type bytes, firmware version */
  memset(&raw, 0, sizeof raw);
  raw_put(&raw, 0x46, 0x36);
  CHECK(cfg_clone_key_decode(key_of(CHIP_ARMSID, "type"), &raw, &v) == 0 && v == 0);
  raw_put(&raw, 0x46, 0x38);
  CHECK(cfg_clone_key_decode(key_of(CHIP_ARMSID, "type"), &raw, &v) == 0 && v == 1);
  raw_put(&raw, 0x46, 0x37);
  CHECK(cfg_clone_key_decode(key_of(CHIP_ARMSID, "type"), &raw, &v) == 0 && v == -1);
  raw_put(&raw, 0x56, 3);
  raw_put(&raw, 0x57, 12);
  CHECK(cfg_clone_key_decode(key_of(CHIP_ARM2SID, "fw-version"), &raw, &v) == 0 && v == ((3 << 8) | 12));
  /* SIDEmu */
  memset(&raw, 0, sizeof raw);
  raw_put(&raw, 0x00, 0x8C);
  raw_put(&raw, 0x01, 0x02);
  raw_put(&raw, 0x08, 0x59);
  raw_put(&raw, 0x04, 0x12);
  raw_put(&raw, 0x05, 0x34);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "model"), &raw, &v) == 0 && v == 4);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "osc1"), &raw, &v) == 0 && v == 1);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "osc2"), &raw, &v) == 0 && v == 0);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "filter"), &raw, &v) == 0 && v == 1);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "leds"), &raw, &v) == 0 && v == 0);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "speech"), &raw, &v) == 0 && v == 1);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "pot-smoothing-x"), &raw, &v) == 0 && v == 5);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "pot-smoothing-y"), &raw, &v) == 0 && v == 9);
  CHECK(cfg_clone_key_decode(key_of(CHIP_SIDEMU, "output-bias"), &raw, &v) == 0 && v == 0x1234);
}

static void test_type_routes(void)
{
  uint8_t type = 0, variant = 9;
  char err[CLONE_CHIPS_ERR_LEN];
  const CloneKey *model = key_of(CHIP_SIDEMU, "model");
  /* 8580 = type 2, 6581 = type 3, variant 0 */
  CHECK(cfg_clone_route_type(key_of(CHIP_PDSID, "type"), 1, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 0);
  CHECK(cfg_clone_route_type(key_of(CHIP_PDSID, "type"), 0, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 0);
  CHECK(cfg_clone_route_type(key_of(CHIP_ARMSID, "type"), 1, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 0);
  CHECK(cfg_clone_route_type(key_of(CHIP_ARM2SID, "type"), 0, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 0);
  /* SIDEmu SID type and variant */
  CHECK(cfg_clone_route_type(model, 0, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 1);
  CHECK(cfg_clone_route_type(model, 1, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 2);
  CHECK(cfg_clone_route_type(model, 2, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 3);
  CHECK(cfg_clone_route_type(model, 3, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 4);
  CHECK(cfg_clone_route_type(model, 4, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 1);
  CHECK(cfg_clone_route_type(model, 6, 0x03, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 6);
  CHECK(cfg_clone_route_type(model, 6, 0x01, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 6);
  CHECK(cfg_clone_route_type(model, 5, 0x01, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 5);
  CHECK(cfg_clone_route_type(model, 7, 0x03, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 7);
  /* A disabled custom model and an unread flags byte are refused */
  CHECK(cfg_clone_route_type(model, 6, 0x00, &type, &variant, err, sizeof err) != 0 && strstr(err, "disabled") != NULL);
  CHECK(cfg_clone_route_type(model, 6, 0x02, &type, &variant, err, sizeof err) != 0);
  CHECK(cfg_clone_route_type(model, 6, -1, &type, &variant, err, sizeof err) != 0);
  /* Only type keys route */
  CHECK(cfg_clone_route_type(key_of(CHIP_SIDEMU, "osc1"), 1, -1, &type, &variant, err, sizeof err) != 0);
  CHECK(cfg_clone_route_type(model, 8, -1, &type, &variant, err, sizeof err) != 0);
  /* Custom model number and flag offset */
  {
    int custom = 0;
    CHECK(cfg_clone_model_is_custom(5, &custom) && custom == 1);
    CHECK(cfg_clone_model_is_custom(7, &custom) && custom == 3);
    CHECK(!cfg_clone_model_is_custom(4, &custom) && !cfg_clone_model_is_custom(8, &custom));
    CHECK(cfg_clone_custom_flags_off(1) == 0x10 && cfg_clone_custom_flags_off(2) == 0x20 && cfg_clone_custom_flags_off(3) == 0x30);
    CHECK(cfg_clone_custom_flags_off(0) == 0 && cfg_clone_custom_flags_off(4) == 0);
  }
}

static void test_pd_plans(void)
{
  /* PDsid read */
  static const CloneStep want_enter[] = {
    CLONE_W(0x1D, 0x50, 6), CLONE_CYC(4), CLONE_W(0x1E, 0x44, 6), CLONE_CYC(4),
    CLONE_R(0x1E, 6), CLONE_EXPECT(0x53),
  };
  static const CloneStep want_exit[] = { CLONE_W(0x1D, 0x00, 6) };
  static const CloneStep want_body[] = { CLONE_R(0x1F, 6), CLONE_R(0x1F, 6) };
  static const CloneStep want_fw[] = { CLONE_R(0x1D, 6) };
  static const char * const type_only[] = { "type" };
  static const char * const fw_only[] = { "fw-version" };
  static const char * const both[] = { "type", "fw-version" };
  CloneChipPlan cp;
  CloneBusResult res;
  CloneRaw raw;
  char err[CLONE_CHIPS_ERR_LEN];
  Mock m;
  int32_t v = -1;
  CHECK(read_plan(CHIP_PDSID, type_only, 1, &cp) == 0);
  CHECK(STEPS_EQ(cp.enter, cp.n_enter, want_enter));
  CHECK(STEPS_EQ(cp.body, cp.n_body, want_body));
  CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_exit));
  CHECK(check_chip_plan(CHIP_PDSID, &cp, err, sizeof err) == 0);
  CHECK(read_plan(CHIP_PDSID, fw_only, 1, &cp) == 0);
  CHECK(STEPS_EQ(cp.body, cp.n_body, want_fw));
  /* Run at base $20: registers $3D/$3E/$3F, 8580 read twice */
  CHECK(read_plan(CHIP_PDSID, both, 2, &cp) == 0);
  {
    static const int script[] = { 0x53, 0x01, 0x03, 0x2A };
    mock_init(&m);
    mock_reads(&m, 4, script);
    CHECK(run_chip(&m, &cp, 0x20, &res) == 1);
    CHECK(strstr(m.log, "# enter\nP1 3D:50@6\nD4\nP1 3E:44@6\nD4\nF\nR 3E@6 -> 53\nEXPECT 53\n") == m.log);
    CHECK(strstr(m.log, "R 3F@6 -> 01\nR 3F@6 -> 03\nR 3D@6 -> 2A\n") != NULL || strstr(m.log, "R 3F@6 -> 01\nF\nR 3F@6 -> 03\nF\nR 3D@6 -> 2A\n") != NULL);
    CHECK(cfg_clone_plan_raw(&cp, 0, res.reads, res.n_reads, &raw, err, sizeof err) == 0);
    CHECK(cfg_clone_key_decode(key_of(CHIP_PDSID, "type"), &raw, &v) == 0 && v == 1);
    CHECK(cfg_clone_key_decode(key_of(CHIP_PDSID, "fw-version"), &raw, &v) == 0 && v == 0x2A);
  }
  /* Two reads that differ are refused */
  {
    static const int script[] = { 0x53, 0x00, 0x01, 0x00 };
    mock_init(&m);
    mock_reads(&m, 4, script);
    CHECK(run_chip(&m, &cp, 0x00, &res) == 1);
    CHECK(cfg_clone_plan_raw(&cp, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0 && strstr(err, "unstable") != NULL);
  }
  /* A wrong identity stops body steps and still runs the exit */
  {
    static const int script[] = { 0x00 };
    mock_init(&m);
    mock_reads(&m, 1, script);
    CHECK(run_chip(&m, &cp, 0x00, &res) == 0);
    CHECK(res.stage == CLONE_STAGE_ENTER && strstr(res.error, "expect failed") != NULL);
    CHECK(strstr(m.log, "R 1F") == NULL);
    CHECK(strstr(m.log, "# exit\nP1 1D:00@6\nF\n") != NULL);
  }
  /* No raw writable key: a write plan is refused */
  {
    CloneSetPair pair;
    CloneRaw all;
    cfg_clone_assumed_raw(CHIP_PDSID, &all);
    pair.key = key_of(CHIP_PDSID, "type");
    pair.value = 1;
    CHECK(cfg_clone_build_write(CHIP_PDSID, &pair, 1, &all, &cp, err, sizeof err) != 0);
  }
}

static void test_arm_plans(void)
{
  /* ARM filter frames */
  static const CloneStep want_enter[] = {
    CLONE_W(0x1D, 0x53, 6), CLONE_W(0x1E, 0x49, 6), CLONE_W(0x1F, 0x44, 6), CLONE_MS(10),
    CLONE_R(0x1B, 4), CLONE_EXPECT(0x4E), CLONE_R(0x1C, 4), CLONE_EXPECT(0x4F),
  };
  static const CloneStep want_exit[] = { CLONE_W(0x1D, 0x00, 6) };
  static const CloneStep want_filter_body[] = {
    CLONE_W(0x1F, 0x48, 6), CLONE_W(0x1E, 0x49, 6), CLONE_MS(10), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4),
  };
  static const CloneStep want_type_body[] = {
    CLONE_W(0x1F, 0x46, 6), CLONE_W(0x1E, 0x49, 6), CLONE_MS(2), CLONE_R(0x1B, 4),
  };
  static const CloneStep want_fw_body[] = {
    CLONE_W(0x1F, 0x56, 6), CLONE_W(0x1E, 0x49, 6), CLONE_MS(2), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4),
  };
  /* Strength 3 with p = q = 0 */
  static const CloneStep want_cmds[] = {
    CLONE_W(0x1F, 0x8C, 6), CLONE_W(0x1E, 0x45, 6), CLONE_MS(10),
    CLONE_W(0x1F, 0x90, 6), CLONE_W(0x1E, 0x45, 6), CLONE_MS(10),
    CLONE_W(0x1F, 0xA0, 6), CLONE_W(0x1E, 0x45, 6), CLONE_MS(10),
    CLONE_W(0x1F, 0xB0, 6), CLONE_W(0x1E, 0x45, 6), CLONE_MS(10),
    CLONE_W(0x1F, 0xC0, 6), CLONE_W(0x1E, 0x45, 6), CLONE_MS(10),
  };
  static const CloneStep want_verify[] = {
    CLONE_W(0x1F, 0x48, 6), CLONE_W(0x1E, 0x49, 6), CLONE_MS(10), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4),
  };
  static const char * const f_only[] = { "filter-6581-strength", "filter-8580-lowest" };
  static const char * const t_only[] = { "type" };
  static const char * const v_only[] = { "fw-version" };
  static const char * const strength3[] = { "filter-6581-strength=3" };
  static const char * const lowest8580[] = { "filter-8580-lowest=0" };
  CloneChipPlan cp, wp;
  CloneSetPair pairs[4];
  CloneRaw raw;
  CloneBusResult res;
  Mock m;
  char err[CLONE_CHIPS_ERR_LEN];
  uint8_t chips[2] = { CHIP_ARMSID, CHIP_ARM2SID };
  int c;
  for (c = 0; c < 2; c++) {
    uint8_t chip = chips[c];
    CHECK(read_plan(chip, f_only, 2, &cp) == 0);
    CHECK(STEPS_EQ(cp.enter, cp.n_enter, want_enter));
    CHECK(STEPS_EQ(cp.body, cp.n_body, want_filter_body));
    CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_exit));
    CHECK(check_chip_plan(chip, &cp, err, sizeof err) == 0);
    CHECK(read_plan(chip, t_only, 1, &cp) == 0 && STEPS_EQ(cp.body, cp.n_body, want_type_body));
    CHECK(read_plan(chip, v_only, 1, &cp) == 0 && STEPS_EQ(cp.body, cp.n_body, want_fw_body));
    /* Strength write */
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x48, 0x00);
    raw_put(&raw, 0x49, 0x00);
    CHECK(write_plan(chip, strength3, 1, &raw, &wp, pairs, err, sizeof err) == 0);
    CHECK(STEPS_EQ(wp.enter, wp.n_enter, want_enter));
    CHECK(wp.n_body == 27);
    CHECK(steps_eq(wp.body + 7, 15, want_cmds, N(want_cmds)));
    CHECK(steps_eq(wp.body + 22, 5, want_verify, N(want_verify)));
    CHECK(STEPS_EQ(wp.exit, wp.n_exit, want_exit));
    CHECK(check_chip_plan(chip, &wp, err, sizeof err) == 0);
  }
  /* Guard steps: query, then the two bytes with their expected value */
  CHECK(wp.body[0].type == CLONE_STEP_W && wp.body[0].val == 0x48);
  CHECK(wp.body[3].type == CLONE_STEP_R && wp.body[4].type == CLONE_STEP_EXPECT && wp.body[4].val == 0x00);
  CHECK(wp.body[5].type == CLONE_STEP_R && wp.body[6].type == CLONE_STEP_EXPECT && wp.body[6].val == 0x00);
  /* Run at base $20 (ARM filter frames), chip answers N O, guard, verify */
  {
    static const int script[] = { 0x4E, 0x4F, 0x00, 0x00, 0xC0, 0x00 };
    CloneSetPair pair;
    int result[4];
    int32_t actual[4];
    mock_init(&m);
    mock_reads(&m, 6, script);
    CHECK(run_chip(&m, &wp, 0x20, &res) == 1);
    CHECK(strstr(m.log, "# enter\nP3 3D:53@6 3E:49@6 3F:44@6\nF\nS15\nF\nR 3B@4 -> 4E\nEXPECT 4E\nF\nR 3C@4 -> 4F\nEXPECT 4F\n") == m.log);
    CHECK(strstr(m.log, "P2 3F:8C@6 3E:45@6\n") != NULL);
    CHECK(strstr(m.log, "P2 3F:C0@6 3E:45@6\n") != NULL);
    CHECK(strstr(m.log, "# exit\nP1 3D:00@6\nF\n") != NULL);
    /* Verify: p = $C0 decodes to strength 3 */
    pair = pairs[0];
    CHECK(cfg_clone_verify_write(&wp, &pair, 1, res.reads, res.n_reads, result, actual, err, sizeof err) == 0);
    CHECK(result[0] == CLONE_VERIFY_OK && actual[0] == 3);
  }
  /* The chip reads another value back */
  {
    static const int script[] = { 0x4E, 0x4F, 0x00, 0x00, 0x70, 0x00 };
    int result[4];
    int32_t actual[4];
    mock_init(&m);
    mock_reads(&m, 6, script);
    CHECK(run_chip(&m, &wp, 0x00, &res) == 1);
    CHECK(cfg_clone_verify_write(&wp, pairs, 1, res.reads, res.n_reads, result, actual, err, sizeof err) == 0);
    CHECK(result[0] == CLONE_VERIFY_MISMATCH && actual[0] == 14);  /* ((7 + 7) & 15) */
  }
  /* The guard read differs from a read session: nothing is written, exit runs */
  {
    static const int script[] = { 0x4E, 0x4F, 0x10, 0x00, 0xC0, 0x00 };
    mock_init(&m);
    mock_reads(&m, 6, script);
    CHECK(run_chip(&m, &wp, 0x00, &res) == 0);
    CHECK(res.stage == CLONE_STAGE_BODY && strstr(res.error, "expect failed") != NULL);
    CHECK(strstr(m.log, "1F:8C") == NULL && strstr(m.log, "1F:C0") == NULL);
    CHECK(strstr(m.log, "# exit\nP1 1D:00@6\nF\n") != NULL);
  }
  /* A wrong identity stops before any command */
  {
    static const int script[] = { 0x4E, 0x00 };
    mock_init(&m);
    mock_reads(&m, 2, script);
    CHECK(run_chip(&m, &wp, 0x00, &res) == 0);
    CHECK(res.stage == CLONE_STAGE_ENTER);
    CHECK(strstr(m.log, "1F:48") == NULL);
    CHECK(strstr(m.log, "# exit\nP1 1D:00@6\nF\n") != NULL);
  }
  /* Other items are re-encoded from the chip state, p = $91 q = $DF */
  {
    static const char * const args[] = { "filter-8580-lowest=0" };
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x48, 0x91);
    raw_put(&raw, 0x49, 0xDF);
    CHECK(write_plan(CHIP_ARMSID, args, 1, &raw, &wp, pairs, err, sizeof err) == 0);
    CHECK(wp.body[7].val == cfg_clone_arm_encode(0, 0));    /* strength 0 */
    CHECK(wp.body[10].val == cfg_clone_arm_encode(1, 2));   /* lowest 6581 2 */
    CHECK(wp.body[13].val == cfg_clone_arm_encode(2, 0));   /* central 8580 0 */
    CHECK(wp.body[16].val == cfg_clone_arm_encode(3, 0));   /* the changed item */
    CHECK(wp.body[19].val == 0xC0);
    CHECK(wp.body[4].val == 0x91 && wp.body[6].val == 0xDF);
  }
  /* An unknown chip state refuses the write before a frame exists */
  {
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x48, 0x80);
    raw_put(&raw, 0x49, 0x00);
    CHECK(write_plan(CHIP_ARMSID, strength3, 1, &raw, &wp, pairs, err, sizeof err) == 0);
    CHECK(write_plan(CHIP_ARMSID, lowest8580, 1, &raw, &wp, pairs, err, sizeof err) == -1 && strstr(err, "not understood") != NULL);
    memset(&raw, 0, sizeof raw);
    CHECK(write_plan(CHIP_ARMSID, strength3, 1, &raw, &wp, pairs, err, sizeof err) == -1);
  }
  /* A requested value repairs an item outside its range, p = $A2 q = $0D (6581 lowest +2) */
  {
    static const char * const lowest6581[] = { "filter-6581-lowest=1" };
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x48, 0xA2);
    raw_put(&raw, 0x49, 0x0D);
    CHECK(write_plan(CHIP_ARM2SID, lowest6581, 1, &raw, &wp, pairs, err, sizeof err) == 0);
    CHECK(wp.body[4].val == 0xA2 && wp.body[6].val == 0x0D);
    CHECK(wp.body[7].val == 0x8A);                          /* strength follin, nibble $A */
    CHECK(wp.body[10].val == cfg_clone_arm_encode(1, 1));   /* the repaired item */
    CHECK(wp.body[13].val == cfg_clone_arm_encode(2, 3));
    CHECK(wp.body[16].val == cfg_clone_arm_encode(3, 0));   /* 30hz */
    CHECK(wp.body[19].val == 0xC0);
    CHECK(write_plan(CHIP_ARM2SID, strength3, 1, &raw, &wp, pairs, err, sizeof err) == -1 && strstr(err, "not understood") != NULL);
    CHECK(write_plan(CHIP_ARM2SID, lowest8580, 1, &raw, &wp, pairs, err, sizeof err) == -1);
  }
  /* Type key and read only key never get a write plan */
  {
    CloneSetPair pair;
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x48, 0x00);
    raw_put(&raw, 0x49, 0x00);
    pair.key = key_of(CHIP_ARMSID, "type");
    pair.value = 1;
    CHECK(cfg_clone_build_write(CHIP_ARMSID, &pair, 1, &raw, &wp, err, sizeof err) != 0);
    pair.key = key_of(CHIP_ARMSID, "fw-version");
    CHECK(cfg_clone_build_write(CHIP_ARMSID, &pair, 1, &raw, &wp, err, sizeof err) != 0);
  }
}

static const char * const arm_mem_names[] = {
  "emulation", "ntsc-fm-ref", "downmix", "connection",
  "map0", "map1", "map2", "map3", "map4", "map5", "map6", "map7",
};

/** Format the ARM2SID key of an image */
static const char * arm_text(const char *name, const CloneRaw *raw)
{
  static char text[64];
  cfg_clone_key_format_raw(key_of(CHIP_ARM2SID, name), raw, text, sizeof text);
  return text;
}

/** Fill an image with replies of memory map queries M, X, L and H */
static void arm_mem_put(CloneRaw *raw, const uint8_t reply[8])
{
  int i;
  memset(raw, 0, sizeof *raw);
  for (i = 0; i < 8; i++) raw_put(raw, (uint8_t)(0x60 + i), reply[i]);
}

static void test_arm_mem_keys(void)
{
  static const CloneStep want_all[] = {
    CLONE_W(0x1F, 0x4D, 6), CLONE_W(0x1E, 0x4D, 6), CLONE_MS(1), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4),
    CLONE_W(0x1F, 0x58, 6), CLONE_W(0x1E, 0x4D, 6), CLONE_MS(1), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4), CLONE_MS(10),
    CLONE_W(0x1F, 0x4C, 6), CLONE_W(0x1E, 0x4D, 6), CLONE_MS(1), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4), CLONE_MS(10),
    CLONE_W(0x1F, 0x48, 6), CLONE_W(0x1E, 0x4D, 6), CLONE_MS(1), CLONE_R(0x1B, 4), CLONE_R(0x1C, 4),
  };
  static const char * const one[] = { "map5" };
  static const char * const mixed[] = { "map0", "filter-6581-strength", "type", "fw-version" };
  CloneChipPlan cp;
  CloneRaw raw;
  CloneSetPair pair;
  char err[CLONE_CHIPS_ERR_LEN], arg[64];
  size_t i;
  /* Read only, set is refused */
  for (i = 0; i < N(arm_mem_names); i++) {
    const CloneKey *k = key_of(CHIP_ARM2SID, arm_mem_names[i]);
    CHECK(k->flags & CLONE_KEYF_RO);
    CHECK(!(k->flags & (CLONE_KEYF_TYPE | CLONE_KEYF_WRITEONLY)));
    snprintf(arg, sizeof arg, "%s=0", arm_mem_names[i]);
    CHECK(cfg_clone_parse_pair(CHIP_ARM2SID, arg, &pair, err, sizeof err) != 0 && strstr(err, "read only") != NULL);
    pair.key = k;
    pair.value = 0;
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x48, 0x00);
    raw_put(&raw, 0x49, 0x00);
    CHECK(cfg_clone_build_write(CHIP_ARM2SID, &pair, 1, &raw, &cp, err, sizeof err) != 0);
  }
  /* All keys: four queries in vendor tool order, inside enter and exit */
  CHECK(read_plan(CHIP_ARM2SID, arm_mem_names, N(arm_mem_names), &cp) == 0);
  CHECK(STEPS_EQ(cp.body, cp.n_body, want_all));
  CHECK(cp.n_reads == 10 && cp.n_exit == 1);
  CHECK(check_chip_plan(CHIP_ARM2SID, &cp, err, sizeof err) == 0);
  CHECK(check_chip_plan(CHIP_ARMSID, &cp, err, sizeof err) != 0);
  /* One key sends its query only */
  CHECK(read_plan(CHIP_ARM2SID, one, 1, &cp) == 0);
  CHECK(cp.n_body == 5 && cp.body[0].val == 0x48 && cp.body[1].val == 0x4D);
  /* The memory map queries follow every other query */
  CHECK(read_plan(CHIP_ARM2SID, mixed, 4, &cp) == 0);
  CHECK(check_chip_plan(CHIP_ARM2SID, &cp, err, sizeof err) == 0);
  CHECK(cp.body[cp.n_body - 6].val == 0x4C && cp.body[cp.n_body - 5].off == 0x1E && cp.body[cp.n_body - 5].val == 0x4D);
  /* Reads end up under their keys */
  {
    static const int script[] = { 0x4E, 0x4F, 0x06, 0x00, 0x01, 0x01, 0x21, 0x43, 0x10, 0x32 };
    CloneBusResult res;
    Mock m;
    CHECK(read_plan(CHIP_ARM2SID, arm_mem_names, N(arm_mem_names), &cp) == 0);
    mock_init(&m);
    mock_reads(&m, 10, script);
    CHECK(run_chip(&m, &cp, 0x00, &res) == 1);
    CHECK(cfg_clone_plan_raw(&cp, 0, res.reads, res.n_reads, &raw, err, sizeof err) == 0);
    CHECK_STR(arm_text("emulation", &raw), "sfx+sid");
    CHECK_STR(arm_text("ntsc-fm-ref", &raw), "ntsc");
    CHECK_STR(arm_text("downmix", &raw), "on");
    CHECK_STR(arm_text("connection", &raw), "socket");
    /* Show the vendor view: socket and sfx+sid give SID/1 sid-l, SID/2 sfx */
    CHECK_STR(arm_text("map0", &raw), "sid-l");
    CHECK_STR(arm_text("map1", &raw), "none");
    CHECK_STR(arm_text("map2", &raw), "none");
    CHECK_STR(arm_text("map3", &raw), "none");
    CHECK_STR(arm_text("map4", &raw), "sfx");
    CHECK_STR(arm_text("map5", &raw), "none");
    CHECK_STR(arm_text("map6", &raw), "none");
    CHECK_STR(arm_text("map7", &raw), "none");
    /* Decode the stored values */
    {
      static const char * const names[8] = { "map0", "map1", "map2", "map3", "map4", "map5", "map6", "map7" };
      static const int stored[8] = { 1, 2, 3, 4, 0, 1, 2, 3 };
      for (i = 0; i < 8; i++) {
        int32_t v = -1;
        CHECK(cfg_clone_key_decode(key_of(CHIP_ARM2SID, names[i]), &raw, &v) == 0 && v == stored[i]);
      }
    }
  }
  /* Emulation modes: bits 1..0, 3 is SFX, bit 2 is the frequency reference */
  {
    static const char * const mode[8] = { "sid", "sfx", "sfx+sid", "sfx", "sid", "sfx", "sfx+sid", "sfx" };
    static const int emu[8] = { 0, 1, 2, 1, 0, 1, 2, 1 };
    int p;
    for (p = 0; p < 8; p++) {
      uint8_t reply[8] = { 0 };
      reply[0] = (uint8_t)p;
      arm_mem_put(&raw, reply);
      CHECK_STR(arm_text("emulation", &raw), mode[p]);
      CHECK_STR(arm_text("ntsc-fm-ref", &raw), p >= 4 ? "ntsc" : "pal");
      CHECK(cfg_clone_arm_emulation(&raw) == emu[p]);
    }
  }
  /* A map value without a name shows none like vendor view,
   * error replies show the raw value */
  {
    static const uint8_t bad_map[8] = { 0, 0, 0, 0, 0xF5, 0x07, 0, 0 };
    static const uint8_t errors[8] = { 0x45, 0x00, 0x45, 0x52, 0x45, 0x52, 0x45, 0x00 };
    arm_mem_put(&raw, bad_map);
    CHECK_STR(arm_text("map0", &raw), "none");
    CHECK_STR(arm_text("map1", &raw), "none");
    CHECK_STR(arm_text("map2", &raw), "none");
    CHECK_STR(arm_text("map3", &raw), "none");
    /* Without emulation mode a map shows the stored value */
    raw.have[0x60] = 0;
    CHECK_STR(arm_text("map0", &raw), "unknown($05)");
    CHECK_STR(arm_text("map1", &raw), "unknown($0F)");
    CHECK_STR(arm_text("map3", &raw), "none");
    arm_mem_put(&raw, errors);
    CHECK_STR(arm_text("emulation", &raw), "unknown($45)");
    CHECK_STR(arm_text("ntsc-fm-ref", &raw), "unknown($45)");
    CHECK(cfg_clone_arm_emulation(&raw) == -1);
    CHECK_STR(arm_text("downmix", &raw), "unknown($45)");
    CHECK_STR(arm_text("connection", &raw), "unknown($52)");
    CHECK_STR(arm_text("map0", &raw), "unknown($45)");
    CHECK_STR(arm_text("map1", &raw), "unknown($45)");
    CHECK_STR(arm_text("map2", &raw), "unknown($52)");
    /* 'E' without 'R' is a map pair */
    CHECK_STR(arm_text("map4", &raw), "unknown($05)");
    CHECK_STR(arm_text("map5", &raw), "sid-m");
  }
  /* Nothing read */
  memset(&raw, 0, sizeof raw);
  CHECK_STR(arm_text("map0", &raw), "unknown");
  CHECK_STR(arm_text("emulation", &raw), "unknown");
  CHECK_STR(arm_text("filter-6581-lowest", &raw), "unknown");
  CHECK(cfg_clone_arm_emulation(&raw) == -1);
  /* A filter item outside its range shows its nibble, the other items stay */
  memset(&raw, 0, sizeof raw);
  raw_put(&raw, 0x48, 0x07);
  raw_put(&raw, 0x49, 0x00);
  CHECK_STR(arm_text("filter-6581-lowest", &raw), "unknown($07)");
  CHECK_STR(arm_text("filter-6581-strength", &raw), "average");
  CHECK_STR(arm_text("filter-8580-central", &raw), "6khz");
  raw_put(&raw, 0x48, 0x80);
  raw_put(&raw, 0x49, 0x47);
  CHECK_STR(arm_text("filter-6581-strength", &raw), "unknown($08)");
  CHECK_STR(arm_text("filter-8580-central", &raw), "unknown($04)");
  CHECK_STR(arm_text("filter-8580-lowest", &raw), "unknown($07)");
  /* The board read: $02 in 6581 lowest */
  raw_put(&raw, 0x48, 0xA2);
  raw_put(&raw, 0x49, 0x0D);
  CHECK_STR(arm_text("filter-6581-strength", &raw), "follin");
  CHECK_STR(arm_text("filter-6581-lowest", &raw), "unknown($02)");
  CHECK_STR(arm_text("filter-8580-central", &raw), "6khz");
  CHECK_STR(arm_text("filter-8580-lowest", &raw), "30hz");
}

static void test_arm_right_channel(void)
{
  static const char * const t[] = { "type" };
  CloneChipPlan cp;
  CloneBusResult res;
  Mock m;
  CHECK(read_plan(CHIP_ARM2SID, t, 1, &cp) == 0);
  /* The identity read answers $00 */
  {
    static const int script[] = { 0x00 };
    mock_init(&m);
    mock_reads(&m, 1, script);
    CHECK(run_chip(&m, &cp, 0x20, &res) == 0);
    CHECK(cfg_clone_arm_right_failed(CHIP_ARM2SID, 2, &res));
    CHECK(!cfg_clone_arm_right_failed(CHIP_ARM2SID, 1, &res));
    CHECK(!cfg_clone_arm_right_failed(CHIP_ARMSID, 2, &res));
  }
  /* A read timeout is no identity failure */
  {
    static const int script[] = { CLONE_BUS_READ_TIMEOUT };
    mock_init(&m);
    mock_reads(&m, 1, script);
    CHECK(run_chip(&m, &cp, 0x20, &res) == 0);
    CHECK(!cfg_clone_arm_right_failed(CHIP_ARM2SID, 2, &res));
  }
  /* A clean run */
  {
    static const int script[] = { 0x4E, 0x4F, 0x38 };
    mock_init(&m);
    mock_reads(&m, 3, script);
    CHECK(run_chip(&m, &cp, 0x20, &res) == 1);
    CHECK(!cfg_clone_arm_right_failed(CHIP_ARM2SID, 2, &res));
  }
}

/* Replies M X L H of the board: sfx+sid, socket, stored sid-l sid-r sid-m none sid-r none none none */
static const uint8_t arm_board[8] = { 0x02, 0x80, 0x00, 0x01, 0x21, 0x04, 0x02, 0x00 };

static void test_arm_sfx_text(void)
{
  char text[2 * CLONE_CHIPS_ERR_LEN];
  uint8_t reply[8];
  CloneRaw raw;
  /* Name SID/1 and SID/2 on pin connection socket */
  arm_mem_put(&raw, arm_board);
  CHECK(cfg_clone_arm_right_text(&raw, text, sizeof text) == 0);
  CHECK_STR(text, "ARM2SID emulation mode reads sfx+sid on pin connection socket: the vendor configurator shows "
                  "SID/1 (map0) sid-l and SID/2 (map4) sfx, SID/2 is the other socket and SID 2 of this socket "
                  "has no SID, this session wrote nothing. Use N = 1");
  memcpy(reply, arm_board, sizeof reply);
  reply[0] = 0x01;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_right_text(&raw, text, sizeof text) == 0);
  CHECK(strstr(text, "mode reads sfx on pin connection socket:") != NULL && strstr(text, "SID/2 (map4) sfx") != NULL);
  /* Keep the mode text on pin connection wire */
  reply[3] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_right_text(&raw, text, sizeof text) == 0);
  CHECK_STR(text, "ARM2SID emulation mode reads sfx: no SID answers on the SID 2 (right) channel in this mode, "
                  "this session wrote nothing. Use N = 1");
  reply[0] = 0x02;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_right_text(&raw, text, sizeof text) == 0);
  CHECK(strstr(text, "mode reads sfx+sid:") != NULL && strstr(text, "Use N = 1") != NULL);
  /* Return no text in mode sid, on an error reply or without an image */
  reply[0] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_right_text(&raw, text, sizeof text) != 0 && text[0] == '\0');
  reply[0] = 0x45;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_right_text(&raw, text, sizeof text) != 0);
  CHECK(cfg_clone_arm_right_text(NULL, text, sizeof text) != 0);
}

static void test_arm_cs2_text(void)
{
  char text[2 * CLONE_CHIPS_ERR_LEN];
  uint8_t reply[8];
  CloneRaw raw;
  /* Replies M X L H: sfx+sid on socket, SFX behind CS2 in map4 */
  arm_mem_put(&raw, arm_board);
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 1, text, sizeof text) == 1);
  CHECK_STR(text, "ARM2SID socket 2 has no config endpoint: the map read through socket 1 SID 1 "
                  "(pin connection socket, emulation mode sfx+sid) places sfx (map4) on CS2, the chip select of "
                  "the second socket, and an adapter in socket 2 carries only CS2 and an address. "
                  "Configure the chip through socket 1 SID 1, nothing was written");
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 2, text, sizeof text) == 1);
  /* SID 1 of socket 1 sits on CS1 */
  CHECK(cfg_clone_arm_cs2_text(&raw, 1, 1, text, sizeof text) == -1 && text[0] == '\0');
  /* SID 2 of socket 1 has no pin on pin connection socket */
  CHECK(cfg_clone_arm_cs2_text(&raw, 1, 2, text, sizeof text) == 1);
  CHECK(strncmp(text, "ARM2SID socket 1 SID 2 has no config endpoint:", 46) == 0);
  /* Mode sid on socket: stored SID role of map4 is the one behind CS2 */
  memcpy(reply, arm_board, sizeof reply);
  reply[0] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 1, text, sizeof text) == 1);
  CHECK(strstr(text, "emulation mode sid) places sid-r (map4) on CS2") != NULL);
  /* No role behind CS2: map4 none */
  reply[6] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 1, text, sizeof text) == -1 && text[0] == '\0');
  CHECK(cfg_clone_arm_cs2_text(&raw, 1, 2, text, sizeof text) == -1);
  /* Wire, mode sid: sid-l map4 and map7, sid-r map5, sid-r in map1 keeps SID 2 of socket 1 reachable */
  reply[0] = 0x00; reply[3] = 0x00; reply[4] = 0x21; reply[5] = 0x00; reply[6] = 0x21; reply[7] = 0x10;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 1, text, sizeof text) == 3);
  CHECK(strstr(text, "(pin connection wire, emulation mode sid) places sid-l (map4, map7), sid-r (map5) on CS2") != NULL);
  CHECK(cfg_clone_arm_cs2_text(&raw, 1, 2, text, sizeof text) == -1);
  /* Wire, mode sid, map1 none: the right SID sits behind CS2 */
  reply[4] = 0x01;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 1, 2, text, sizeof text) == 3);
  /* Wire, mode sfx+sid: SFX in map6 and map7, map1 shown none */
  reply[0] = 0x02;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 1, 2, text, sizeof text) == 2);
  CHECK(strstr(text, "emulation mode sfx+sid) places sfx (map6, map7) on CS2") != NULL);
  /* Wire, mode sfx: the SID slots are dimmed, map4 and map5 are no roles */
  reply[0] = 0x01;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 1, text, sizeof text) == 2);
  CHECK(strstr(text, "places sfx (map6, map7) on CS2") != NULL);
  /* Return -1 for an error reply and without an image */
  reply[0] = 0x45;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_cs2_text(&raw, 2, 1, text, sizeof text) == -1);
  CHECK(cfg_clone_arm_cs2_text(NULL, 2, 1, text, sizeof text) == -1);
}

static void test_arm_map_note(void)
{
  /* Vendor view of arm_board per emulation mode (sid, sfx, sfx+sid) and pin connection (wire, socket) */
  static const char * const shown[3][2][8] = {
    { { "sid-l", "sid-r", "sid-m", "none", "sid-r", "none", "none", "none" },
      { "sid-l", "none", "none", "none", "sid-r", "none", "none", "none" } },
    { { "sid-l", "sid-r", "sid-m", "none", "sid-r", "none", "sfx", "sfx" },
      { "sid-l", "none", "none", "none", "sfx", "none", "none", "none" } },
    { { "sid-l", "none", "none", "none", "none", "none", "sfx", "sfx" },
      { "sid-l", "none", "none", "none", "sfx", "none", "none", "none" } },
  };
  const CloneKey *all[CLONE_CHIPS_MAX_KEYS];
  const CloneKey *list[CLONE_CHIPS_MAX_KEYS];
  char text[2 * CLONE_CHIPS_ERR_LEN];
  uint8_t reply[8];
  CloneRaw raw;
  size_t n, i;
  int p, s;
  for (i = 0; i < N(arm_mem_names); i++) all[i] = key_of(CHIP_ARM2SID, arm_mem_names[i]);
  n = N(arm_mem_names);
  /* Check every emulation mode and pin connection, mode 3 is sfx */
  for (p = 0; p < 8; p++) {
    int emu = ((p & 3) == 3) ? 1 : (p & 3);
    for (s = 0; s < 2; s++) {
      memcpy(reply, arm_board, sizeof reply);
      reply[0] = (uint8_t)p;
      reply[3] = (uint8_t)s;
      arm_mem_put(&raw, reply);
      for (i = 0; i < 8; i++) CHECK_STR(arm_text(arm_mem_names[4 + i], &raw), shown[emu][s][i]);
    }
  }
  /* Show sid-l for $D400 storing sid-r or sid-m outside mode sid */
  memcpy(reply, arm_board, sizeof reply);
  reply[0] = 0x01;
  reply[3] = 0x00;
  reply[4] = 0x22;
  arm_mem_put(&raw, reply);
  CHECK_STR(arm_text("map0", &raw), "sid-l");
  reply[4] = 0x24;
  arm_mem_put(&raw, reply);
  CHECK_STR(arm_text("map0", &raw), "sid-l");
  reply[0] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK_STR(arm_text("map0", &raw), "sid-m");
  /* Name stored values of the board */
  arm_mem_put(&raw, arm_board);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 3);
  CHECK_STR(text, "the chip stores map1=sid-r map2=sid-m map4=sid-r, the values above are the vendor "
                  "configurator view of emulation mode sfx+sid on pin connection socket");
  /* Name the dimmed keys in mode sfx and sid */
  memcpy(reply, arm_board, sizeof reply);
  reply[0] = 0x01;
  reply[3] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 9);
  CHECK_STR(text, "the chip stores map6=none map7=none, the values above are the vendor configurator view of "
                  "emulation mode sfx on pin connection wire; unused in emulation mode sfx: downmix map0 map1 "
                  "map2 map3 map4 map5");
  reply[3] = 0x01;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 5);
  CHECK(strstr(text, "; unused in emulation mode sfx: downmix map0") != NULL);
  reply[0] = 0x00;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 3);
  CHECK(strstr(text, "the chip stores map1=sid-r map2=sid-m, ") != NULL &&
        strstr(text, "; unused in emulation mode sid: ntsc-fm-ref") != NULL);
  /* Name an unnamed nibble by value, skip a slot showing its stored value */
  memcpy(reply, arm_board, sizeof reply);
  reply[7] = 0x07;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 4);
  CHECK(strstr(text, "map6=$07") != NULL && strstr(text, "map7=") == NULL);
  /* Skip a map query error reply and keys outside the list */
  memcpy(reply, arm_board, sizeof reply);
  reply[6] = 0x45;
  reply[7] = 0x52;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 2);
  CHECK(strstr(text, "map4") == NULL);
  memcpy(reply, arm_board, sizeof reply);
  reply[0] = 0x01;
  reply[2] = 0x45;
  reply[3] = 0x52;
  arm_mem_put(&raw, reply);
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 0 && text[0] == '\0');
  arm_mem_put(&raw, arm_board);
  list[0] = key_of(CHIP_ARM2SID, "map0");
  list[1] = key_of(CHIP_ARM2SID, "emulation");
  CHECK(cfg_clone_arm_map_note(list, 2, &raw, text, sizeof text) == 0 && text[0] == '\0');
  /* Without the emulation mode no slot is named */
  raw.have[0x60] = 0;
  CHECK(cfg_clone_arm_map_note(all, n, &raw, text, sizeof text) == 0);
  /* Name a filter item outside its range
   * with the value its vendor configurator shows */
  memset(&raw, 0, sizeof raw);
  raw_put(&raw, 0x48, 0xA2);
  raw_put(&raw, 0x49, 0x0D);
  list[0] = key_of(CHIP_ARM2SID, "filter-6581-strength");
  list[1] = key_of(CHIP_ARM2SID, "filter-6581-lowest");
  CHECK(cfg_clone_arm_map_note(list, 2, &raw, text, sizeof text) == 1);
  CHECK_STR(text, "filter-6581-lowest stores nibble $2 (signed +2) outside its range -1..+1, the vendor configurator shows 215hz");
  /* Negative nibble and the other ranges */
  raw_put(&raw, 0x48, 0x80);
  raw_put(&raw, 0x49, 0x4C);
  list[0] = key_of(CHIP_ARM2SID, "filter-6581-strength");
  list[1] = key_of(CHIP_ARM2SID, "filter-8580-central");
  list[2] = key_of(CHIP_ARM2SID, "filter-8580-lowest");
  CHECK(cfg_clone_arm_map_note(list, 3, &raw, text, sizeof text) == 3);
  CHECK(strstr(text, "filter-6581-strength stores nibble $8 (signed -8) outside its range -7..+7, the vendor configurator shows average") != NULL);
  CHECK(strstr(text, "filter-8580-central stores nibble $4 (signed +4) outside its range -3..+3, the vendor configurator shows 6khz") != NULL);
  CHECK(strstr(text, "filter-8580-lowest stores nibble $C (signed -4) outside its range -3..+3, the vendor configurator shows 100hz") != NULL);
  raw_put(&raw, 0x48, 0xA2);
  raw_put(&raw, 0x49, 0x0D);
  list[0] = key_of(CHIP_ARM2SID, "filter-6581-strength");
  list[1] = key_of(CHIP_ARM2SID, "filter-6581-lowest");
  list[0] = key_of(CHIP_ARMSID, "filter-6581-lowest");
  CHECK(cfg_clone_arm_map_note(list, 1, &raw, text, sizeof text) == 1);
  /* Append emulation and connection once for a memory map key */
  list[0] = key_of(CHIP_ARM2SID, "map4");
  CHECK(cfg_clone_arm_note_keys(list, 1, CLONE_CHIPS_MAX_KEYS) == 3);
  CHECK(list[1] == key_of(CHIP_ARM2SID, "emulation") && list[2] == key_of(CHIP_ARM2SID, "connection"));
  CHECK(cfg_clone_arm_note_keys(list, 3, CLONE_CHIPS_MAX_KEYS) == 3);
  CHECK(cfg_clone_arm_note_keys(list, 1, 2) == 2);
  list[0] = key_of(CHIP_ARM2SID, "downmix");
  CHECK(cfg_clone_arm_note_keys(list, 1, CLONE_CHIPS_MAX_KEYS) == 3);
  list[0] = key_of(CHIP_ARM2SID, "type");
  CHECK(cfg_clone_arm_note_keys(list, 1, CLONE_CHIPS_MAX_KEYS) == 1);
  /* Run extended read plan and build a note from it */
  {
    static const char * const names[] = { "map4", "emulation", "connection" };
    static const int script[] = { 0x4E, 0x4F, 0x02, 0x00, 0x00, 0x01, 0x04, 0x02 };
    CloneChipPlan cp;
    CloneBusResult res;
    Mock m;
    char err[CLONE_CHIPS_ERR_LEN];
    CHECK(read_plan(CHIP_ARM2SID, names, 3, &cp) == 0);
    CHECK(check_chip_plan(CHIP_ARM2SID, &cp, err, sizeof err) == 0);
    mock_init(&m);
    mock_reads(&m, 8, script);
    CHECK(run_chip(&m, &cp, 0x00, &res) == 1);
    CHECK(cfg_clone_plan_raw(&cp, 0, res.reads, res.n_reads, &raw, err, sizeof err) == 0);
    list[0] = key_of(CHIP_ARM2SID, "map4");
    CHECK(cfg_clone_arm_map_note(list, 1, &raw, text, sizeof text) == 1);
  }
}

static void test_custom_core(void)
{
  static const char * const src = "the requested SID type is";
  char err[CLONE_CHIPS_ERR_LEN];
  uint8_t core = 0xFF;
  /* Pass a matching core */
  CHECK(cfg_clone_check_custom_core(1, 0x01, 3, src, &core, err, sizeof err) == 0 && core == 3);
  CHECK(cfg_clone_check_custom_core(2, 0x03, 2, src, &core, err, sizeof err) == 0 && core == 2);
  CHECK(cfg_clone_check_custom_core(3, 0x07, 2, src, NULL, err, sizeof err) == 0);
  /* Refuse another core */
  CHECK(cfg_clone_check_custom_core(1, 0x03, 3, src, &core, err, sizeof err) != 0 && core == 2);
  CHECK_STR(err, "custom model 1 has the 8580 core (flags $03), the requested SID type is 6581");
  CHECK(cfg_clone_check_custom_core(3, 0x05, 2, "the board config SID type is", &core, err, sizeof err) != 0 && core == 3);
  CHECK_STR(err, "custom model 3 has the 6581 core (flags $05), the board config SID type is 8580");
  /* Refuse disabled and unread flags */
  CHECK(cfg_clone_check_custom_core(2, 0x02, 2, src, &core, err, sizeof err) != 0 && core == 0);
  CHECK_STR(err, "custom model 2 is disabled in the chip");
  CHECK(cfg_clone_check_custom_core(2, -1, 2, src, &core, err, sizeof err) != 0 && core == 0);
  CHECK(strstr(err, "not read") != NULL);
  /* Pass a type without a SID core */
  CHECK(cfg_clone_check_custom_core(1, 0x03, 0, src, &core, err, sizeof err) == 0 && core == 2);
  CHECK(cfg_clone_check_custom_core(1, 0x01, 1, src, NULL, err, sizeof err) == 0);
  CHECK(cfg_clone_check_custom_core(1, 0x01, 4, src, NULL, err, sizeof err) == 0);
}

/** Check a body of two ARM writes between nothing and the exit block */
static int arm_pair_ok(uint8_t chip, uint8_t off1, uint8_t val1, uint8_t off2, uint8_t val2)
{
  CloneStep ex[1] = { CLONE_W(0x1D, 0x00, 6) };
  CloneStep body[2] = { CLONE_W(off1, val1, 6), CLONE_W(off2, val2, 6) };
  CloneBusPlan plan;
  char err[CLONE_CHIPS_ERR_LEN];
  plan.enter = NULL; plan.n_enter = 0; plan.body = body; plan.n_body = 2; plan.exit = ex; plan.n_exit = 1;
  return cfg_clone_check_plan(chip, &plan, err, sizeof err) == 0;
}

static void test_arm_mem_whitelist(void)
{
  static const char writes[] = "01234567RSECrsecmxlh";
  int v, i, n_arg = 0, n_other = 0;
  char err[CLONE_CHIPS_ERR_LEN];
  /* $1f then $1e 'M': the four query arguments, on ARM2SID only */
  for (v = 0; v < 256; v++) {
    int query = (v == 'M' || v == 'X' || v == 'L' || v == 'H');
    CHECK(arm_pair_ok(CHIP_ARM2SID, 0x1F, (uint8_t)v, 0x1E, 'M') == query);
    CHECK(!arm_pair_ok(CHIP_ARMSID, 0x1F, (uint8_t)v, 0x1E, 'M'));
    n_arg += arm_pair_ok(CHIP_ARM2SID, 0x1F, (uint8_t)v, 0x1E, 'M');
  }
  CHECK(n_arg == 4);
  /* The other order: no other $1f value while $1e holds 'M' */
  for (v = 0; v < 256; v++) {
    CloneStep ex[1] = { CLONE_W(0x1D, 0x00, 6) };
    CloneStep body[3] = { CLONE_W(0x1F, 'M', 6), CLONE_W(0x1E, 'M', 6), CLONE_W(0x1F, 0, 6) };
    CloneBusPlan plan;
    body[2].val = (uint8_t)v;
    plan.enter = NULL; plan.n_enter = 0; plan.body = body; plan.n_body = 3; plan.exit = ex; plan.n_exit = 1;
    CHECK((cfg_clone_check_plan(CHIP_ARM2SID, &plan, err, sizeof err) == 0) ==
          (v == 'M' || v == 'X' || v == 'L' || v == 'H'));
  }
  /* Memory map writes never pass */
  for (i = 0; i < 8; i++) {
    for (v = 0; v < 16; v++)
      CHECK(!arm_pair_ok(CHIP_ARM2SID, 0x1F, (uint8_t)(0x80 | (i << 4) | v), 0x1E, 'M'));
  }
  for (i = 0; writes[i] != '\0'; i++) CHECK(!arm_pair_ok(CHIP_ARM2SID, 0x1F, (uint8_t)writes[i], 0x1E, 'M'));
  /* No argument, command before argument, other commands with new arguments */
  CHECK(!arm_pair_ok(CHIP_ARM2SID, 0x1D, 0x00, 0x1E, 'M'));
  CHECK(!arm_pair_ok(CHIP_ARM2SID, 0x1E, 'M', 0x1F, 'M'));
  for (i = 0; i < 3; i++) {
    static const uint8_t args[3] = { 'M', 'X', 'L' };
    CHECK(!arm_pair_ok(CHIP_ARM2SID, 0x1F, args[i], 0x1E, 'E'));
    CHECK(!arm_pair_ok(CHIP_ARM2SID, 0x1F, args[i], 0x1E, 'I'));
    CHECK(!arm_pair_ok(CHIP_ARMSID, 0x1F, args[i], 0x1D, 0x00));
  }
  /* $1e takes 'I', 'E' and 'M' only */
  for (v = 0; v < 256; v++) {
    if (v == 'I' || v == 'E' || v == 'M') continue;
    n_other += arm_pair_ok(CHIP_ARM2SID, 0x1F, 'H', 0x1E, (uint8_t)v);
    n_other += arm_pair_ok(CHIP_ARM2SID, 0x1F, 0x80, 0x1E, (uint8_t)v);
  }
  CHECK(n_other == 0);
}

static void test_sidemu_plans(void)
{
  /* SIDEmu read and register write */
  static const CloneStep want_enter[] = {
    CLONE_W(0x1E, 0x42, 6), CLONE_CYC(38), CLONE_W(0x1E, 0x45, 6), CLONE_CYC(38),
    CLONE_W(0x1E, 0xFE, 6), CLONE_CYC(38), CLONE_W(0x1F, 0x00, 6), CLONE_CYC(38),
    CLONE_R(0x1F, 6), CLONE_EXPECT(0x53), CLONE_CYC(38),
  };
  static const CloneStep want_exit[] = {
    CLONE_W(0x1E, 0x42, 6), CLONE_CYC(38), CLONE_W(0x1E, 0x60, 6), CLONE_CYC(38),
  };
  static const CloneStep want_rd0[] = {
    CLONE_W(0x1E, 0x00, 6), CLONE_CYC(38), CLONE_R(0x1F, 6), CLONE_CYC(38),
  };
  static const char * const filter_only[] = { "filter", "osc1" };
  CloneChipPlan cp, wp;
  CloneSetPair pairs[4];
  CloneRaw raw;
  CloneBusResult res;
  Mock m;
  char err[CLONE_CHIPS_ERR_LEN];
  CHECK(read_plan(CHIP_SIDEMU, filter_only, 2, &cp) == 0);
  CHECK(STEPS_EQ(cp.enter, cp.n_enter, want_enter));
  CHECK(STEPS_EQ(cp.body, cp.n_body, want_rd0));  /* Both keys live in offset 0, read once */
  CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_exit));
  CHECK(check_chip_plan(CHIP_SIDEMU, &cp, err, sizeof err) == 0);
  /* Frames at base $20: the select register is $3E */
  {
    static const int script[] = { 0x53, 0x8C };
    mock_init(&m);
    mock_reads(&m, 2, script);
    CHECK(run_chip(&m, &cp, 0x20, &res) == 1);
    CHECK(strstr(m.log, "# enter\nP1 3E:42@6\nD38\nP1 3E:45@6\nD38\nP1 3E:FE@6\nD38\nP1 3F:00@6\nD38\nF\nR 3F@6 -> 53\nEXPECT 53\nD38\n") == m.log);
    CHECK(strstr(m.log, "# exit\nP1 3E:42@6\nD38\nP1 3E:60@6\nD38\nF\n") != NULL);
  }
  /* All keys: offsets $00..$08 once each in order */
  {
    const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
    size_t n = cfg_clone_chip_keys(CHIP_SIDEMU, keys, CLONE_CHIPS_MAX_KEYS);
    CHECK(cfg_clone_build_read(CHIP_SIDEMU, keys, n, &cp, err, sizeof err) == 0);
    CHECK(cp.n_tags == 9);
    CHECK(cp.tags[0].tag == 0x00 && cp.tags[8].tag == 0x08 && cp.tags[8].idx == 9);
    CHECK(check_chip_plan(CHIP_SIDEMU, &cp, err, sizeof err) == 0);
  }
  /* Custom flags session */
  CHECK(cfg_clone_build_custom_flags(2, &cp, err, sizeof err) == 0);
  CHECK(cp.body[0].off == 0x1E && cp.body[0].val == 0x20 && cp.n_body == 4);
  CHECK(check_chip_plan(CHIP_SIDEMU, &cp, err, sizeof err) == 0);
  CHECK(cfg_clone_build_custom_flags(0, &cp, err, sizeof err) != 0);
  /* Flag arithmetic through the write plan */
  {
    static const struct { const char *arg; uint8_t off; uint8_t old_val; uint8_t want; } cases[] = {
      { "osc2=off", 0x00, 0xFF, 0xEF },
      { "filter=on", 0x00, 0x04, 0x84 },
      { "extin=on", 0x00, 0x00, 0x40 },
      { "osc1=on", 0x00, 0x00, 0x08 },
      { "osc3=on", 0x00, 0x07, 0x27 },
      { "leds=on", 0x01, 0x02, 0x03 },
      { "speech=off", 0x01, 0x03, 0x01 },
      { "pot-smoothing-x=5", 0x08, 0x09, 0x59 },
      { "pot-smoothing-y=9", 0x08, 0x50, 0x59 },
    };
    size_t i;
    for (i = 0; i < N(cases); i++) {
      const char *args[1];
      args[0] = cases[i].arg;
      memset(&raw, 0, sizeof raw);
      raw_put(&raw, cases[i].off, cases[i].old_val);
      CHECK(write_plan(CHIP_SIDEMU, args, 1, &raw, &wp, pairs, err, sizeof err) == 0);
      CHECK(se_written_byte(&wp, cases[i].off) == cases[i].want);
      CHECK(se_write_count(&wp) == 1);
      CHECK(check_chip_plan(CHIP_SIDEMU, &wp, err, sizeof err) == 0);
    }
  }
  /* Keys of one register merge into one read-modify-write */
  {
    static const char * const args[] = { "osc1=off", "osc3=off", "leds=on", "pot-smoothing-x=1" };
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x00, 0xFF);
    raw_put(&raw, 0x01, 0x00);
    raw_put(&raw, 0x08, 0x2F);
    CHECK(write_plan(CHIP_SIDEMU, args, 4, &raw, &wp, pairs, err, sizeof err) == 0);
    CHECK(se_write_count(&wp) == 3);
    CHECK(se_written_byte(&wp, 0x00) == 0xD7);
    CHECK(se_written_byte(&wp, 0x01) == 0x01);
    CHECK(se_written_byte(&wp, 0x08) == 0x1F);
    CHECK(STEPS_EQ(wp.enter, wp.n_enter, want_enter));
    CHECK(STEPS_EQ(wp.exit, wp.n_exit, want_exit));
    /* Offset 0: guard read with the old byte, write, verify read */
    CHECK(steps_eq(wp.body, 4, want_rd0, N(want_rd0)) == 0);  /* the guard has an EXPECT step in it */
    CHECK(wp.body[2].type == CLONE_STEP_R && wp.body[3].type == CLONE_STEP_EXPECT && wp.body[3].val == 0xFF);
  }
  /* Run: chip state $FF, one key off, verify reads $EF */
  {
    static const char * const args[] = { "osc2=off" };
    static const int script[] = { 0x53, 0xFF, 0xEF };
    int result[4];
    int32_t actual[4];
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x00, 0xFF);
    CHECK(write_plan(CHIP_SIDEMU, args, 1, &raw, &wp, pairs, err, sizeof err) == 0);
    mock_init(&m);
    mock_reads(&m, 3, script);
    CHECK(run_chip(&m, &wp, 0x00, &res) == 1);
    CHECK(strstr(m.log, "P1 1E:00@6\nD38\nP1 1F:EF@6\nD38\n") != NULL);
    CHECK(cfg_clone_verify_write(&wp, pairs, 1, res.reads, res.n_reads, result, actual, err, sizeof err) == 0);
    CHECK(result[0] == CLONE_VERIFY_OK && actual[0] == 0);
    /* The chip changed since a read session: guard stops before writing */
    {
      static const int changed[] = { 0x53, 0xF7, 0xE7 };
      mock_init(&m);
      mock_reads(&m, 3, changed);
      CHECK(run_chip(&m, &wp, 0x00, &res) == 0);
      CHECK(res.stage == CLONE_STAGE_BODY && strstr(res.error, "expect failed") != NULL);
      CHECK(strstr(m.log, "1F:EF") == NULL);
      CHECK(strstr(m.log, "# exit\nP1 1E:42@6\nD38\nP1 1E:60@6\nD38\nF\n") != NULL);
    }
    /* A readback that differs is a mismatch */
    {
      static const int bad[] = { 0x53, 0xFF, 0xFF };
      mock_init(&m);
      mock_reads(&m, 3, bad);
      CHECK(run_chip(&m, &wp, 0x00, &res) == 1);
      CHECK(cfg_clone_verify_write(&wp, pairs, 1, res.reads, res.n_reads, result, actual, err, sizeof err) == 0);
      CHECK(result[0] == CLONE_VERIFY_MISMATCH && actual[0] == 1);
    }
  }
  /* Refusals: model and read only keys, a missing byte */
  {
    CloneSetPair pair;
    memset(&raw, 0, sizeof raw);
    raw_put(&raw, 0x00, 0x00);
    pair.key = key_of(CHIP_SIDEMU, "model");
    pair.value = 1;
    CHECK(cfg_clone_build_write(CHIP_SIDEMU, &pair, 1, &raw, &wp, err, sizeof err) != 0);
    pair.key = key_of(CHIP_SIDEMU, "test-signal-bits");
    pair.value = 1;
    CHECK(cfg_clone_build_write(CHIP_SIDEMU, &pair, 1, &raw, &wp, err, sizeof err) != 0);
    pair.key = key_of(CHIP_SIDEMU, "leds");
    CHECK(cfg_clone_build_write(CHIP_SIDEMU, &pair, 1, &raw, &wp, err, sizeof err) != 0);  /* offset 1 not read */
  }
  /* A new byte that changes the model bits fails */
  CHECK(cfg_clone_sidemu_byte_ok(0x00, 0x04, 0x84));
  CHECK(!cfg_clone_sidemu_byte_ok(0x00, 0x04, 0x05));
  CHECK(!cfg_clone_sidemu_byte_ok(0x00, 0xFF, 0xF8));
  CHECK(cfg_clone_sidemu_byte_ok(0x01, 0x02, 0x03));
  CHECK(!cfg_clone_sidemu_byte_ok(0x01, 0x00, 0x04));
  CHECK(cfg_clone_sidemu_byte_ok(0x08, 0x00, 0xFF));
  CHECK(!cfg_clone_sidemu_byte_ok(0x02, 0x00, 0x00));
}

/* Whitelist: refusals and the exit block */

static int check_se_write(uint8_t sel, uint8_t val)
{
  CloneStep body[4];
  CloneStep ex[4] = {
    CLONE_W(0x1E, 0x42, 6), CLONE_CYC(38), CLONE_W(0x1E, 0x60, 6), CLONE_CYC(38),
  };
  CloneBusPlan plan;
  char err[CLONE_CHIPS_ERR_LEN];
  body[0] = (CloneStep)CLONE_W(0x1E, sel, 6);
  body[1] = (CloneStep)CLONE_CYC(38);
  body[2] = (CloneStep)CLONE_W(0x1F, val, 6);
  body[3] = (CloneStep)CLONE_CYC(38);
  plan.enter = NULL; plan.n_enter = 0;
  plan.body = body; plan.n_body = 4;
  plan.exit = ex; plan.n_exit = 4;
  return cfg_clone_check_plan(CHIP_SIDEMU, &plan, err, sizeof err);
}

static void test_whitelist(void)
{
  static const CloneStep pd_exit[] = { CLONE_W(0x1D, 0x00, 6) };
  char err[CLONE_CHIPS_ERR_LEN];
  CloneBusPlan plan;
  unsigned i;
  /* No write to $FF, $FE, $11, $FC, $02 or $04 */
  {
    static const uint8_t bad[] = { 0xFF, 0xFE, 0x11, 0xFC, 0x02, 0x04, 0x03, 0x05, 0x06, 0x07, 0x09, 0x10, 0x20, 0x30, 0x3D, 0xFD, 0xFB };
    for (i = 0; i < N(bad); i++) CHECK(check_se_write(bad[i], 0x55) != 0);
    CHECK(check_se_write(0x00, 0x55) == 0);
    CHECK(check_se_write(0x01, 0x55) == 0);
    CHECK(check_se_write(0x08, 0x55) == 0);
  }
  /* The identity probe writes index 0 at $FE, nothing else may */
  CHECK(check_se_write(0xFE, 0x00) == 0);
  /* The command offset: save, reload and recompute are refused */
  CHECK(check_se_write(0xFF, 0xFF) != 0 && check_se_write(0xFF, 0xFE) != 0 && check_se_write(0xFF, 0x00) != 0);
  /* A data write while the enter command byte is selected, or with nothing selected */
  {
    CloneStep body[2] = { CLONE_W(0x1E, 0x45, 6), CLONE_W(0x1F, 0xFF, 6) };
    CloneStep ex[4] = { CLONE_W(0x1E, 0x42, 6), CLONE_CYC(38), CLONE_W(0x1E, 0x60, 6), CLONE_CYC(38) };
    CloneStep body2[1] = { CLONE_W(0x1F, 0x01, 6) };
    plan.enter = NULL; plan.n_enter = 0; plan.body = body; plan.n_body = 2; plan.exit = ex; plan.n_exit = 4;
    CHECK(cfg_clone_check_plan(CHIP_SIDEMU, &plan, err, sizeof err) != 0);
    plan.body = body2; plan.n_body = 1;
    CHECK(cfg_clone_check_plan(CHIP_SIDEMU, &plan, err, sizeof err) != 0);
  }
  /* Other registers are refused */
  {
    CloneStep body[1] = { CLONE_W(0x18, 0x0F, 6) };
    CloneStep ex[4] = { CLONE_W(0x1E, 0x42, 6), CLONE_CYC(38), CLONE_W(0x1E, 0x60, 6), CLONE_CYC(38) };
    plan.enter = NULL; plan.n_enter = 0; plan.body = body; plan.n_body = 1; plan.exit = ex; plan.n_exit = 4;
    CHECK(cfg_clone_check_plan(CHIP_SIDEMU, &plan, err, sizeof err) != 0);
  }
  CHECK(cfg_clone_sidemu_write_off_ok(0x00) && cfg_clone_sidemu_write_off_ok(0x01) && cfg_clone_sidemu_write_off_ok(0x08));
  for (i = 2; i < 256; i++) {
    if (i == 8) continue;
    CHECK(!cfg_clone_sidemu_write_off_ok((uint8_t)i));
  }
  /* A plan without the exit block is refused for every chip */
  {
    CloneStep body[1] = { CLONE_R(0x1F, 6) };
    plan.enter = NULL; plan.n_enter = 0; plan.body = body; plan.n_body = 1; plan.exit = NULL; plan.n_exit = 0;
    CHECK(cfg_clone_check_plan(CHIP_PDSID, &plan, err, sizeof err) != 0 && strstr(err, "exit") != NULL);
    CHECK(cfg_clone_check_plan(CHIP_ARMSID, &plan, err, sizeof err) != 0);
    CHECK(cfg_clone_check_plan(CHIP_ARM2SID, &plan, err, sizeof err) != 0);
    CHECK(cfg_clone_check_plan(CHIP_SIDEMU, &plan, err, sizeof err) != 0);
    plan.exit = pd_exit; plan.n_exit = 1;
    CHECK(cfg_clone_check_plan(CHIP_PDSID, &plan, err, sizeof err) == 0);
    CHECK(cfg_clone_check_plan(CHIP_ARMSID, &plan, err, sizeof err) == 0);
    CHECK(cfg_clone_check_plan(CHIP_SIDEMU, &plan, err, sizeof err) != 0);  /* SIDEmu has its own exit */
    CHECK(cfg_clone_check_plan(CHIP_SKPICO, &plan, err, sizeof err) != 0);
  }
  /* PDsid: no type write, no paddle magic, no other register */
  {
    CloneStep ex[1] = { CLONE_W(0x1D, 0x00, 6) };
    CloneStep t1[1] = { CLONE_W(0x1F, 0x01, 6) };
    CloneStep t2[1] = { CLONE_W(0x1E, 0x41, 6) };
    CloneStep t3[3] = { CLONE_W(0x1D, 0x50, 6), CLONE_W(0x1E, 0x44, 6), CLONE_R(0x1F, 6) };
    CloneStep t4[1] = { CLONE_W(0x1C, 0x00, 6) };
    plan.enter = NULL; plan.n_enter = 0; plan.exit = ex; plan.n_exit = 1;
    plan.body = t1; plan.n_body = 1;
    CHECK(cfg_clone_check_plan(CHIP_PDSID, &plan, err, sizeof err) != 0 && strstr(err, "CLONE_SET_SIDTYPE") != NULL);
    plan.body = t2;
    CHECK(cfg_clone_check_plan(CHIP_PDSID, &plan, err, sizeof err) != 0);
    plan.body = t4;
    CHECK(cfg_clone_check_plan(CHIP_PDSID, &plan, err, sizeof err) != 0);
    plan.body = t3; plan.n_body = 3;
    CHECK(cfg_clone_check_plan(CHIP_PDSID, &plan, err, sizeof err) == 0);
  }
  /* ARM: no flash save, no type command, no unknown argument, RAM save and filters pass */
  {
    CloneStep ex[1] = { CLONE_W(0x1D, 0x00, 6) };
    CloneStep flash[2] = { CLONE_W(0x1F, 0xCF, 6), CLONE_W(0x1E, 0x45, 6) };
    CloneStep type6[2] = { CLONE_W(0x1F, 0x36, 6), CLONE_W(0x1E, 0x45, 6) };
    CloneStep type8[2] = { CLONE_W(0x1F, 0x38, 6), CLONE_W(0x1E, 0x45, 6) };
    CloneStep stale[2] = { CLONE_W(0x1F, 0x44, 6), CLONE_W(0x1E, 0x45, 6) };
    CloneStep cmd_first[1] = { CLONE_W(0x1E, 0x45, 6) };
    CloneStep ram[2] = { CLONE_W(0x1F, 0xC0, 6), CLONE_W(0x1E, 0x45, 6) };
    CloneStep filt[2] = { CLONE_W(0x1F, 0xB3, 6), CLONE_W(0x1E, 0x45, 6) };
    CloneStep letter[1] = { CLONE_W(0x1E, 0x50, 6) };
    CloneStep reg[1] = { CLONE_W(0x1B, 0x00, 6) };
    uint8_t chips[2] = { CHIP_ARMSID, CHIP_ARM2SID };
    int c;
    plan.enter = NULL; plan.n_enter = 0; plan.exit = ex; plan.n_exit = 1;
    for (c = 0; c < 2; c++) {
      plan.body = flash; plan.n_body = 2;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = type6;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = type8;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = stale;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = cmd_first; plan.n_body = 1;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = letter;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = reg;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) != 0);
      plan.body = ram; plan.n_body = 2;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) == 0);
      plan.body = filt;
      CHECK(cfg_clone_check_plan(chips[c], &plan, err, sizeof err) == 0);
    }
  }
}

/* Every plan from the builders carries an exit block and passes a whitelist */
static void test_exit_on_every_plan(void)
{
  static const uint8_t chips[] = { CHIP_PDSID, CHIP_ARMSID, CHIP_ARM2SID, CHIP_SIDEMU };
  static const CloneStep pd_arm_exit[] = { CLONE_W(0x1D, 0x00, 6) };
  static const CloneStep se_exit[] = {
    CLONE_W(0x1E, 0x42, 6), CLONE_CYC(38), CLONE_W(0x1E, 0x60, 6), CLONE_CYC(38),
  };
  char err[CLONE_CHIPS_ERR_LEN];
  unsigned c;
  for (c = 0; c < N(chips); c++) {
    const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
    size_t n = cfg_clone_chip_keys(chips[c], keys, CLONE_CHIPS_MAX_KEYS);
    CloneChipPlan cp;
    CloneRaw raw;
    size_t i;
    /* Read plan of all keys and of every single key */
    CHECK(cfg_clone_build_read(chips[c], keys, n, &cp, err, sizeof err) == 0);
    CHECK(chips[c] == CHIP_SIDEMU ? STEPS_EQ(cp.exit, cp.n_exit, se_exit) : STEPS_EQ(cp.exit, cp.n_exit, pd_arm_exit));
    CHECK(check_chip_plan(chips[c], &cp, err, sizeof err) == 0);
    for (i = 0; i < n; i++) {
      CHECK(cfg_clone_build_read(chips[c], &keys[i], 1, &cp, err, sizeof err) == 0);
      CHECK(cp.n_exit > 0);
      CHECK(chips[c] == CHIP_SIDEMU ? STEPS_EQ(cp.exit, cp.n_exit, se_exit) : STEPS_EQ(cp.exit, cp.n_exit, pd_arm_exit));
      CHECK(check_chip_plan(chips[c], &cp, err, sizeof err) == 0);
    }
    /* Write plan of every raw writable key and value */
    cfg_clone_assumed_raw(chips[c], &raw);
    for (i = 0; i < n; i++) {
      CloneSetPair pair;
      int32_t v;
      if (keys[i]->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE)) continue;
      pair.key = keys[i];
      for (v = keys[i]->min; v <= keys[i]->max; v++) {
        pair.value = v;
        if (cfg_clone_build_write(chips[c], &pair, 1, &raw, &cp, err, sizeof err) != 0) {
          CHECK(0 && "write plan builds");
          continue;
        }
        checks++;
        CHECK(chips[c] == CHIP_SIDEMU ? STEPS_EQ(cp.exit, cp.n_exit, se_exit) : STEPS_EQ(cp.exit, cp.n_exit, pd_arm_exit));
        CHECK(check_chip_plan(chips[c], &cp, err, sizeof err) == 0);
      }
    }
  }
  /* The custom flags plan */
  {
    CloneChipPlan cp;
    int custom;
    for (custom = 1; custom <= 3; custom++) {
      CHECK(cfg_clone_build_custom_flags(custom, &cp, err, sizeof err) == 0);
      CHECK(STEPS_EQ(cp.exit, cp.n_exit, se_exit));
      CHECK(check_chip_plan(CHIP_SIDEMU, &cp, err, sizeof err) == 0);
    }
  }
  /* A failing body read still runs the exit block of a built plan */
  {
    static const char * const f[] = { "filter-6581-strength" };
    static const int script[] = { 0x4E, 0x4F, CLONE_BUS_READ_TIMEOUT };
    CloneChipPlan cp;
    CloneBusResult res;
    Mock m;
    CHECK(read_plan(CHIP_ARMSID, f, 1, &cp) == 0);
    mock_init(&m);
    mock_reads(&m, 3, script);
    CHECK(run_chip(&m, &cp, 0x00, &res) == 0);
    CHECK(res.stage == CLONE_STAGE_BODY && strstr(res.error, "read timeout") != NULL);
    CHECK(strstr(m.log, "# exit\nP1 1D:00@6\nF\n") != NULL);
  }
}

static void test_chip_dry_run(void)
{
  static const char * const names[] = { "fw-version" };
  static const char * const args[] = { "osc2=off" };
  CloneChipPlan cp;
  CloneSetPair pairs[2];
  CloneRaw raw;
  char text[4096], err[CLONE_CHIPS_ERR_LEN];
  CloneBusPlan view;
  const char *want_pd =
    "# enter\n"
    "PACKET 1\n  1D:50 c6\n"
    "DELAY 4\n"
    "PACKET 1\n  1E:44 c6\n"
    "DELAY 4\n"
    "FLUSH\n"
    "READ 1E c6\n"
    "EXPECT 53\n"
    "# body\n"
    "FLUSH\n"
    "READ 1D c6\n"
    "# exit\n"
    "PACKET 1\n  1D:00 c6\n"
    "FLUSH\n";
  CHECK(read_plan(CHIP_PDSID, names, 1, &cp) == 0);
  cfg_clone_plan_view(&cp, &view);
  cfg_clone_dry_run(&view, 0x00, text, sizeof text);
  CHECK_STR(text, want_pd);
  /* A dry run needs no read values: an assumed image builds the write plan */
  cfg_clone_assumed_raw(CHIP_SIDEMU, &raw);
  CHECK(write_plan(CHIP_SIDEMU, args, 1, &raw, &cp, pairs, err, sizeof err) == 0);
  cfg_clone_plan_view(&cp, &view);
  cfg_clone_dry_run(&view, 0x00, text, sizeof text);
  CHECK(strstr(text, "# enter\n") == text);
  CHECK(strstr(text, "EXPECT 53\n") != NULL);
  CHECK(strstr(text, "EXPECT 00\n") != NULL);
  CHECK(strstr(text, "  1F:00 c6\n") != NULL);  /* osc2 off from an assumed $00 */
  CHECK(strstr(text, "# exit\n") != NULL);
  /* Custom flags are assumed enabled with a 6581 core */
  cfg_clone_assumed_raw(CHIP_SIDEMU, &raw);
  CHECK(raw.val[0x10] == 0x01 && raw.val[0x20] == 0x01 && raw.val[0x30] == 0x01 && raw.val[0x00] == 0x00);
  /* The key list text */
  {
    static char keys[32768];
    int len = cfg_clone_format_keys(keys, sizeof keys, 0);
    CHECK(len > 0 && (size_t)len < sizeof keys);
    CHECK(strstr(keys, "PDSID (--clone-chip pdsid)") != NULL);
    CHECK(strstr(keys, "osc1") != NULL && strstr(keys, "filter-8580-central") != NULL);
    CHECK(strstr(keys, "12khz 10khz 8khz 6khz 5khz 4khz 3khz") != NULL);
    CHECK(strstr(keys, "paddle") == NULL);
    len = cfg_clone_format_keys(keys, sizeof keys, CHIP_SIDEMU);
    CHECK(strstr(keys, "SIDEmu") != NULL && strstr(keys, "PDSID") == NULL && len > 0);
    CHECK(cfg_clone_format_keys(keys, sizeof keys, CHIP_SKPICO) > 0);
    CHECK(cfg_clone_format_keys(keys, sizeof keys, CHIP_REDIPSID) == 0);
  }
}

/* SKPico, FPGASID and BackSID */

/** Fill the mock script of a SKPico read: 32 version bytes, then 64 profile bytes */
static void sk_script(Mock *m, const uint8_t *ver, const uint8_t *cfg)
{
  int script[96];
  int i;
  for (i = 0; i < 32; i++) script[i] = ver[i];
  for (i = 0; i < 64; i++) script[32 + i] = cfg[i];
  mock_reads(m, 96, script);
}

/** Version string bytes of a SKPico, raw as the chip returns them */
static void sk_version(uint8_t *ver, int u64)
{
  memset(ver, 0, 32);
  ver[0] = 0x53; ver[1] = 0x4B; ver[2] = 0x10; ver[3] = 0x09; ver[4] = 0x03; ver[5] = 0x0F;
  ver[8] = 0x32; ver[9] = 0x32;
  ver[11] = u64 ? 0x55 : 0x00;
}

/** Run the SKPico read plan on a mock and decode its image */
static int sk_read_image(const uint8_t *ver, const uint8_t *cfg, CloneRaw *raw, CloneBusResult *res, Mock *m)
{
  const CloneKey *k = key_of(CHIP_SKPICO, "sid1-type");
  CloneChipPlan cp;
  char err[CLONE_CHIPS_ERR_LEN];
  if (cfg_clone_build_read(CHIP_SKPICO, &k, 1, &cp, err, sizeof err) != 0) return -1;
  mock_init(m);
  sk_script(m, ver, cfg);
  if (run_chip(m, &cp, 0x00, res) != 1) return -2;
  return cfg_clone_plan_raw(&cp, 0, res->reads, res->n_reads, raw, err, sizeof err);
}

static void test_sk_keys(void)
{
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  char text[96], err[CLONE_CHIPS_ERR_LEN];
  uint8_t type = 0, variant = 9;
  CloneSetPair pair;
  CHECK(cfg_clone_chip_keys(CHIP_SKPICO, keys, CLONE_CHIPS_MAX_KEYS) == 15);
  CHECK(cfg_clone_chip_keys_line(CHIP_SKPICO, 0, keys, CLONE_CHIPS_MAX_KEYS) == 14);
  CHECK(cfg_clone_chip_keys_line(CHIP_SKPICO, 1, keys, CLONE_CHIPS_MAX_KEYS) == 15);
  CHECK(cfg_clone_chip_supported(CHIP_SKPICO) && cfg_clone_chip_max_sid(CHIP_SKPICO) == 2);
  CHECK(key_of(CHIP_SKPICO, "sid1-type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_SKPICO, "sid2-type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_SKPICO, "clockspeed")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_SKPICO, "register-read")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_SKPICO, "trigger")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_SKPICO, "pot-filter")->flags & CLONE_KEYF_RO);
  /* Addressing is a later key of the key set */
  CHECK(cfg_clone_key_find(CHIP_SKPICO, "sid2-address", &keys[0]) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_FPGASID, "mode", &keys[0]) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_FPGASID, "sid2-address", &keys[0]) == CLONE_KEY_LATER);
  /* Parsing: range, read only, display only values */
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-volume=14", &pair, err, sizeof err) == 0 && pair.value == 14);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-volume=15", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-digiboost=15", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "digidetect=on", &pair, err, sizeof err) == 0 && pair.value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "clockspeed=1", &pair, err, sizeof err) != 0 && strstr(err, "read only") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "register-read=0", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-type=none", &pair, err, sizeof err) != 0 && strstr(err, "display only") != NULL);
  /* SID 2 none and fm-passive parse, line check refuses them on the regular line */
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-type=none", &pair, err, sizeof err) == 0 && pair.value == 3);
  CHECK(pair.line == CLONE_NAMES_ANY);
  CHECK(cfg_clone_pair_line_check(&pair, 0, err, sizeof err) != 0 && strstr(err, "display only") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-type=fm-passive", &pair, err, sizeof err) == 0 && pair.value == 5);
  CHECK(pair.line == CLONE_NAMES_REGULAR);
  CHECK(cfg_clone_pair_line_check(&pair, 0, err, sizeof err) != 0 && strstr(err, "display only") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-address=1", &pair, err, sizeof err) != 0 && strstr(err, "not available") != NULL);
  /* Type requests */
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-type=8580-digiboost", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 1);
  CHECK(cfg_clone_key_type_sid(pair.key) == 1);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-type=fmopl", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 4 && variant == 0);
  CHECK(cfg_clone_key_type_sid(pair.key) == 2);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-type=6581", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-type=8580", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 0);
  /* The display only values do not route even when built by hand */
  CHECK(cfg_clone_route_type(key_of(CHIP_SKPICO, "sid1-type"), 3, -1, &type, &variant, err, sizeof err) != 0);
  CHECK(cfg_clone_route_type(key_of(CHIP_SKPICO, "sid2-type"), 5, -1, &type, &variant, err, sizeof err) != 0);
  /* Line rules */
  CHECK(cfg_clone_key_line_check(key_of(CHIP_SKPICO, "fm-volume"), 0, err, sizeof err) != 0 && strstr(err, "U64") != NULL);
  CHECK(cfg_clone_key_line_check(key_of(CHIP_SKPICO, "fm-volume"), 1, err, sizeof err) == 0);
  CHECK(cfg_clone_key_line_check(key_of(CHIP_SKPICO, "sid2-volume"), 0, err, sizeof err) == 0);
  CHECK(cfg_clone_key_line_check(key_of(CHIP_SKPICO, "sid2-volume"), 1, err, sizeof err) == 0);
  {
    static const char * const open_keys[] = {
      "sid1-type", "sid1-digiboost", "sid1-volume", "sid2-type", "sid2-digiboost", "panning", "balance", "digidetect"
    };
    size_t i;
    for (i = 0; i < N(open_keys); i++) {
      CHECK(cfg_clone_key_line_check(key_of(CHIP_SKPICO, open_keys[i]), 0, err, sizeof err) == 0);
      CHECK(cfg_clone_key_line_check(key_of(CHIP_SKPICO, open_keys[i]), 1, err, sizeof err) == 0);
    }
  }
  /* Value names of SID 2 type on the two lines */
  cfg_clone_key_format_value_ex(key_of(CHIP_SKPICO, "sid2-type"), 6, 1, text, sizeof text);
  CHECK_STR(text, "8580-boost-pst");
  cfg_clone_key_format_value_ex(key_of(CHIP_SKPICO, "sid2-type"), 4, 1, text, sizeof text);
  CHECK_STR(text, "6581-pst");
  cfg_clone_key_format_value_ex(key_of(CHIP_SKPICO, "sid2-type"), 4, 0, text, sizeof text);
  CHECK_STR(text, "fmopl");
  cfg_clone_key_format_value_ex(key_of(CHIP_SKPICO, "sid2-type"), 6, 0, text, sizeof text);
  CHECK_STR(text, "unknown");
  cfg_clone_key_format_value(key_of(CHIP_SKPICO, "trigger"), 0x2A, text, sizeof text);
  CHECK_STR(text, "$2A");
}

static void test_sk_plans(void)
{
  /* Version decode and default profile */
  static const uint8_t regular_cfg[64] = { 1, 12, 1, 14, 0, 0, 0, 0, 3, 12, 0, 14, 5 };
  uint8_t cfg[64], ver[32];
  CloneRaw raw;
  CloneBusResult res;
  Mock m;
  CloneChipPlan cp, wp;
  CloneSetPair pairs[4];
  char err[CLONE_CHIPS_ERR_LEN], text[8192];
  const CloneKey *k = key_of(CHIP_SKPICO, "sid1-type");
  size_t i;
  memcpy(cfg, regular_cfg, sizeof regular_cfg);
  memset(cfg + 13, 0, sizeof cfg - 13);
  cfg[58] = 7; cfg[60] = 15;
  /* Read plan shape */
  CHECK(cfg_clone_build_read(CHIP_SKPICO, &k, 1, &cp, err, sizeof err) == 0);
  CHECK(cp.n_enter == 109 && cp.n_body == 65 && cp.n_exit == 1 && cp.n_reads == 96);
  CHECK(cp.enter[0].type == CLONE_STEP_W && cp.enter[0].off == 0x1F && cp.enter[0].val == 0xFF);
  CHECK(cp.enter[1].off == 0x1D && cp.enter[1].val == 0xFA);
  CHECK(cp.enter[2].type == CLONE_STEP_CYC && cp.enter[2].n == 10);
  CHECK(cp.enter[3].off == 0x1D && cp.enter[3].val == 0xFA);
  CHECK(cp.enter[4].off == 0x1E && cp.enter[4].val == 0xE0);
  CHECK(cp.enter[5].type == CLONE_STEP_CYC && cp.enter[6].type == CLONE_STEP_R && cp.enter[6].off == 0x1D && cp.enter[6].n == 4);
  CHECK(cp.enter[7].type == CLONE_STEP_EXPECT && cp.enter[7].val == 0x53);
  CHECK(cp.body[0].type == CLONE_STEP_W && cp.body[0].off == 0x1E && cp.body[0].val == 0x00);
  CHECK(cp.body[1].type == CLONE_STEP_R && cp.body[1].off == 0x1D && cp.body[1].n == 4);
  {
    static const CloneStep want_exit[] = { CLONE_W(0x1F, 0xFD, 6) };
    CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_exit));
  }
  CHECK(check_chip_plan(CHIP_SKPICO, &cp, err, sizeof err) == 0);
  /* Regular line: u64fw false, signature OR-ed with $60 */
  sk_version(ver, 0);
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0);
  CHECK(raw.u64fw == 0 && raw.val[0x82] == 0x70 && raw.val[0x83] == 0x69 && raw.val[0x84] == 0x63 && raw.val[0x85] == 0x6F);
  CHECK(raw.val[0x88] == 0x32 && raw.val[0x89] == 0x32);
  CHECK(strstr(m.log, "# enter\nP2 1F:FF@6 1D:FA@6\nD10\nP2 1D:FA@6 1E:E0@6\nD10\nF\nR 1D@4 -> 53\nEXPECT 53\n") != NULL);
  CHECK(strstr(m.log, "# exit\nP1 1F:FD@6\n") != NULL);
  for (i = 0; i < 64; i++) CHECK(raw.have[i] && raw.val[i] == cfg[i]);
  sk_version(ver, 1);
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0 && raw.u64fw == 1);
  /* Identity: another signature stops in ENTER, EXIT still runs, nothing else is read */
  sk_version(ver, 0);
  ver[1] = 0x49;
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == -2);
  CHECK(res.stage == CLONE_STAGE_ENTER && strstr(res.error, "expect failed") != NULL);
  CHECK(strstr(m.log, "# exit\nP1 1F:FD@6\n") != NULL);
  sk_version(ver, 0);
  ver[2] = 0x11;
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == -2 && res.stage == CLONE_STAGE_ENTER);
  /* Host check after the OR:
   * a version string that passes all guards but is no SKpico */
  {
    uint8_t reads[96];
    sk_version(ver, 0);
    memcpy(reads, ver, 32);
    memset(reads + 32, 0, 64);
    cfg_clone_build_read(CHIP_SKPICO, &k, 1, &cp, err, sizeof err);
    CHECK(cfg_clone_plan_raw(&cp, 0, reads, 96, &raw, err, sizeof err) == 0);
    reads[4] = 0x00;  /* 0x00 | 0x60 is not 0x63 */
    CHECK(cfg_clone_plan_raw(&cp, 0, reads, 96, &raw, err, sizeof err) != 0 && strstr(err, "identity") != NULL);
  }
  /* A short read is refused */
  {
    uint8_t reads[50] = { 0 };
    memcpy(reads, ver, 32);
    CHECK(cfg_clone_plan_raw(&cp, 0, reads, sizeof reads, &raw, err, sizeof err) != 0);
  }
  /* sid1-volume = 10 changes byte 3 only, the other 63 stay */
  sk_version(ver, 0);
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0);
  {
    static const char * const a[] = { "sid1-volume=10" };
    CHECK(write_plan(CHIP_SKPICO, a, 1, &raw, &wp, pairs, err, sizeof err) == 0);
  }
  CHECK(wp.n_enter == 3 && wp.n_body == 65 && wp.n_exit == 2);
  {
    static const CloneStep want_enter[] = { CLONE_W(0x1F, 0xFF, 6), CLONE_W(0x1D, 0xFA, 6), CLONE_W(0x1E, 0x00, 6) };
    static const CloneStep want_exit[] = { CLONE_W(0x1F, 0xFD, 6), CLONE_MS(5) };
    CHECK(STEPS_EQ(wp.enter, wp.n_enter, want_enter));
    CHECK(STEPS_EQ(wp.exit, wp.n_exit, want_exit));
  }
  for (i = 0; i < 64; i++) {
    CHECK(wp.body[i].type == CLONE_STEP_W && wp.body[i].off == 0x1D && wp.body[i].n == 6);
    CHECK(wp.body[i].val == (i == 3 ? 0x0A : cfg[i]));
  }
  CHECK(wp.body[64].type == CLONE_STEP_W && wp.body[64].off == 0x1D && wp.body[64].val == 0xFE);
  CHECK(check_chip_plan(CHIP_SKPICO, &wp, err, sizeof err) == 0);
  /* Dry run text, merged packets of 15 and apply in the last one */
  {
    CloneBusPlan view;
    cfg_clone_plan_view(&wp, &view);
    cfg_clone_dry_run(&view, 0x00, text, sizeof text);
    CHECK(strstr(text, "# enter\nPACKET 3\n  1F:FF c6\n  1D:FA c6\n  1E:00 c6\n# body\nPACKET 15\n  1D:01 c6\n  1D:0C c6\n  1D:01 c6\n  1D:0A c6\n") != NULL);
    CHECK(strstr(text, "  1D:FE c6\n# exit\nPACKET 1\n  1F:FD c6\nFLUSH\nSLEEP 10 ms\n") != NULL);
    {
      /* Four packets of 15 and one of 5 (4 profile bytes and the apply) */
      const char *p = text;
      int n15 = 0, n5 = 0;
      while ((p = strstr(p, "PACKET ")) != NULL) {
        if (!strncmp(p, "PACKET 15\n", 10)) n15++;
        if (!strncmp(p, "PACKET 5\n", 9)) n5++;
        p += 7;
      }
      CHECK(n15 == 4 && n5 == 1);
    }
  }
  /* Write session on the mock: frames at a chip base of $20 */
  mock_init(&m);
  CHECK(run_chip(&m, &wp, 0x20, &res) == 1);
  CHECK(strstr(m.log, "P3 3F:FF@6 3D:FA@6 3E:00@6\n") != NULL);
  CHECK(strstr(m.log, "3D:FE@6\n") != NULL && strstr(m.log, "P1 3F:FD@6\nF\nS10\n") != NULL);
  /* Range, forbidden bytes */
  {
    static const char * const bad[] = { "sid1-volume=15" };
    CHECK(write_plan(CHIP_SKPICO, bad, 1, &raw, &wp, pairs, err, sizeof err) == -2);
  }
  for (i = 0; i < 64; i++) {
    CloneRaw r2 = raw;
    static const uint8_t forbid[] = { 0xFA, 0xFB, 0xFC, 0xFD, 0xFE, 0xFF };
    size_t j;
    for (j = 0; j < N(forbid); j += 5) {  /* FA and FF are enough for every index */
      static const char * const a[] = { "panning=3" };
      r2.val[i] = forbid[j];
      CHECK(write_plan(CHIP_SKPICO, a, 1, &r2, &wp, pairs, err, sizeof err) == -1);
      CHECK(strstr(err, "$FA or higher") != NULL);
    }
  }
  {
    CloneRaw r2 = raw;
    static const char * const a[] = { "panning=3" };
    r2.val[0] = 4;
    CHECK(write_plan(CHIP_SKPICO, a, 1, &r2, &wp, pairs, err, sizeof err) == -1);
    r2 = raw; r2.val[8] = 6;
    CHECK(write_plan(CHIP_SKPICO, a, 1, &r2, &wp, pairs, err, sizeof err) == -1);  /* Regular line stops at 5 */
    r2 = raw; r2.val[8] = 5;
    CHECK(write_plan(CHIP_SKPICO, a, 1, &r2, &wp, pairs, err, sizeof err) == 0);
    r2 = raw; r2.have[40] = 0;
    CHECK(write_plan(CHIP_SKPICO, a, 1, &r2, &wp, pairs, err, sizeof err) == -1);
  }
  /* RMW keeps every untouched byte for a pattern profile and several keys */
  {
    CloneRaw r2 = raw;
    static const char * const a[] = { "panning=3", "balance=9", "sid2-digiboost=4", "digidetect=on", "sid1-digiboost=2" };
    CloneSetPair p5[5];
    for (i = 0; i < 64; i++) r2.val[i] = (uint8_t)(i * 3 + 1);  /* 1..190, below $FA */
    r2.val[0] = 2; r2.val[8] = 3;
    CHECK(write_plan(CHIP_SKPICO, a, 5, &r2, &wp, p5, err, sizeof err) == 0);
    for (i = 0; i < 64; i++) {
      uint8_t want = r2.val[i];
      if (i == 12) want = 3;
      if (i == 58) want = 9;
      if (i == 9) want = 4;
      if (i == 61) want = 1;
      if (i == 1) want = 2;
      CHECK(wp.body[i].val == want);
    }
  }
  /* Regular line: sid2-volume is [11], fm-volume does not exist */
  {
    static const char * const a[] = { "sid2-volume=7" };
    static const char * const f[] = { "fm-volume=5" };
    CHECK(write_plan(CHIP_SKPICO, a, 1, &raw, &wp, pairs, err, sizeof err) == 0);
    CHECK(wp.body[11].val == 7 && wp.body[10].val == 0);
    CHECK(write_plan(CHIP_SKPICO, f, 1, &raw, &wp, pairs, err, sizeof err) == -1 && strstr(err, "U64 firmware only") != NULL);
  }
  /* U64 line: sid2-volume is [10], fm-volume is [11], defaults 14 and 14 */
  {
    CloneRaw u64;
    static const char * const a[] = { "sid2-volume=7" };
    static const char * const f[] = { "fm-volume=5" };
    static const char * const both[] = { "sid2-volume=3", "fm-volume=4" };
    static const char * const open5[] = { "sid1-digiboost=5", "sid1-volume=6", "sid2-digiboost=7", "panning=3",
                                          "balance=9" };
    static const char * const digi[] = { "digidetect=on" };
    CloneSetPair p5[5];
    CloneSetPair p2[2];
    cfg_clone_assumed_raw_line(CHIP_SKPICO, 1, &u64);
    CHECK(u64.u64fw == 1 && u64.val[0] == 1 && u64.val[8] == 3 && u64.val[10] == 14 && u64.val[11] == 14);
    CHECK(write_plan(CHIP_SKPICO, a, 1, &u64, &wp, pairs, err, sizeof err) == 0);
    CHECK(wp.body[10].val == 7 && wp.body[11].val == 14);
    CHECK(write_plan(CHIP_SKPICO, f, 1, &u64, &wp, pairs, err, sizeof err) == 0);
    CHECK(wp.body[10].val == 14 && wp.body[11].val == 5);
    CHECK(write_plan(CHIP_SKPICO, both, 2, &u64, &wp, p2, err, sizeof err) == 0);
    CHECK(wp.body[10].val == 3 && wp.body[11].val == 4);
    CHECK(check_chip_plan(CHIP_SKPICO, &wp, err, sizeof err) == 0);
    /* Digiboost, volume, panning, balance and digidetect are writable on the U64 line */
    CHECK(write_plan(CHIP_SKPICO, open5, 5, &u64, &wp, p5, err, sizeof err) == 0);
    CHECK(wp.body[1].val == 5 && wp.body[3].val == 6 && wp.body[9].val == 7 && wp.body[12].val == 3 && wp.body[58].val == 9);
    CHECK(wp.body[10].val == 14 && wp.body[11].val == 14 && wp.body[8].val == 3);
    CHECK(check_chip_plan(CHIP_SKPICO, &wp, err, sizeof err) == 0);
    CHECK(write_plan(CHIP_SKPICO, digi, 1, &u64, &wp, pairs, err, sizeof err) == 0 && wp.body[61].val == 1);
    /* [8] = 6 (pseudo stereo of boosted 8580) is legal on the U64 line */
    u64.val[8] = 6;
    CHECK(write_plan(CHIP_SKPICO, a, 1, &u64, &wp, pairs, err, sizeof err) == 0 && wp.body[8].val == 6);
    u64.val[8] = 7;
    CHECK(write_plan(CHIP_SKPICO, a, 1, &u64, &wp, pairs, err, sizeof err) == -1);
    /* Key decode follows the image line */
    {
      int32_t v = -1;
      cfg_clone_assumed_raw_line(CHIP_SKPICO, 1, &u64);
      u64.val[10] = 9;
      CHECK(cfg_clone_key_decode(key_of(CHIP_SKPICO, "sid2-volume"), &u64, &v) == 0 && v == 9);
      CHECK(cfg_clone_key_decode(key_of(CHIP_SKPICO, "fm-volume"), &u64, &v) == 0 && v == 14);
      cfg_clone_assumed_raw_line(CHIP_SKPICO, 0, &u64);
      u64.val[11] = 6;
      CHECK(cfg_clone_key_decode(key_of(CHIP_SKPICO, "sid2-volume"), &u64, &v) == 0 && v == 6);
    }
  }
  /* Type keys and read only keys never build a raw write */
  {
    CloneSetPair p;
    p.key = key_of(CHIP_SKPICO, "sid1-type"); p.value = 1;
    CHECK(cfg_clone_build_write(CHIP_SKPICO, &p, 1, &raw, &wp, err, sizeof err) != 0);
    p.key = key_of(CHIP_SKPICO, "clockspeed"); p.value = 1;
    CHECK(cfg_clone_build_write(CHIP_SKPICO, &p, 1, &raw, &wp, err, sizeof err) != 0);
    p.key = key_of(CHIP_SKPICO, "register-read"); p.value = 0;
    CHECK(cfg_clone_build_write(CHIP_SKPICO, &p, 1, &raw, &wp, err, sizeof err) != 0);
  }
  /* Verify against an image read after the write */
  {
    CloneRaw after = raw;
    static const char * const a[] = { "sid1-volume=10", "digidetect=on" };
    CloneSetPair p2[2];
    int result[2];
    int32_t actual[2];
    CHECK(write_plan(CHIP_SKPICO, a, 2, &raw, &wp, p2, err, sizeof err) == 0);
    after.val[3] = 10; after.val[61] = 1;
    CHECK(cfg_clone_verify_raw(&after, p2, 2, result, actual, err, sizeof err) == 0);
    CHECK(result[0] == CLONE_VERIFY_OK && result[1] == CLONE_VERIFY_OK);
    after.val[61] = 0;
    CHECK(cfg_clone_verify_raw(&after, p2, 2, result, actual, err, sizeof err) == 0);
    CHECK(result[1] == CLONE_VERIFY_MISMATCH && actual[1] == 0);
  }
  /* Exit block on every read and write plan of every key and value, on both lines */
  {
    int u64;
    for (u64 = 0; u64 <= 1; u64++) {
      const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
      size_t n = cfg_clone_chip_keys(CHIP_SKPICO, keys, CLONE_CHIPS_MAX_KEYS);
      CloneRaw img;
      cfg_clone_assumed_raw_line(CHIP_SKPICO, u64, &img);
      for (i = 0; i < n; i++) {
        CloneSetPair p;
        int32_t v;
        static const CloneStep leave[] = { CLONE_W(0x1F, 0xFD, 6) };
        static const CloneStep leave_ms[] = { CLONE_W(0x1F, 0xFD, 6), CLONE_MS(5) };
        CHECK(cfg_clone_build_read(CHIP_SKPICO, &keys[i], 1, &cp, err, sizeof err) == 0);
        CHECK(STEPS_EQ(cp.exit, cp.n_exit, leave) && check_chip_plan(CHIP_SKPICO, &cp, err, sizeof err) == 0);
        if (keys[i]->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE)) continue;
        p.key = keys[i];
        for (v = keys[i]->min; v <= keys[i]->max; v++) {
          int rc;
          p.value = v;
          rc = cfg_clone_build_write(CHIP_SKPICO, &p, 1, &img, &wp, err, sizeof err);
          if (cfg_clone_key_line_check(keys[i], u64, err, sizeof err) != 0) {
            CHECK(rc != 0);
            continue;
          }
          CHECK(rc == 0 && STEPS_EQ(wp.exit, wp.n_exit, leave_ms) && check_chip_plan(CHIP_SKPICO, &wp, err, sizeof err) == 0);
        }
      }
    }
  }
}

/** Build a SKPico style plan from steps for the whitelist tests */
static int sk_check_steps(const CloneStep *enter, size_t ne, const CloneStep *body, size_t nb,
                          const CloneStep *exit, size_t nx, char *err, size_t cap)
{
  CloneBusPlan p = make_plan(enter, ne, body, nb, exit, nx);
  return cfg_clone_check_plan(CHIP_SKPICO, &p, err, cap);
}

static void test_sk_whitelist(void)
{
  /* Forbidden writes and the state machine */
  static const CloneStep leave[] = { CLONE_W(0x1F, 0xFD, 6) };
  static const CloneStep enter_ok[] = { CLONE_W(0x1F, 0xFF, 6), CLONE_W(0x1D, 0xFA, 6), CLONE_W(0x1E, 0x00, 6) };
  char err[CLONE_CHIPS_ERR_LEN];
  CloneStep body[80];
  size_t i;
  for (i = 0; i < 64; i++) body[i] = (CloneStep)CLONE_W(0x1D, 0x01, 6);
  body[64] = (CloneStep)CLONE_W(0x1D, 0xFE, 6);
  CHECK(sk_check_steps(enter_ok, 3, body, 65, leave, 1, err, sizeof err) == 0);
  /* Forbidden writes in the body */
  {
    static const CloneStep f1[] = { CLONE_W(0x1D, 0xFB, 6) };
    static const CloneStep f2[] = { CLONE_W(0x1F, 0xFB, 6) };
    static const CloneStep f3[] = { CLONE_W(0x1D, 0xFF, 6) };
    static const CloneStep f4[] = { CLONE_W(0x1F, 0xFF, 6) };
    static const CloneStep f5[] = { CLONE_W(0x1D, 0xFD, 6) };
    static const CloneStep f6[] = { CLONE_W(0x1D, 0xFC, 6) };
    static const CloneStep f7[] = { CLONE_W(0x1E, 0x01, 6) };
    static const CloneStep f8[] = { CLONE_W(0x1C, 0x00, 6) };
    static const CloneStep f9[] = { CLONE_W(0x00, 0x00, 6) };
    CHECK(sk_check_steps(NULL, 0, f1, 1, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, f1, 1, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, f2, 1, leave, 1, err, sizeof err) != 0 && strstr(err, "$FB") != NULL);
    CHECK(sk_check_steps(enter_ok, 3, f3, 1, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, f4, 1, leave, 1, err, sizeof err) != 0);  /* $1f FF only in ENTER */
    CHECK(sk_check_steps(enter_ok, 3, f5, 1, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, f6, 1, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, f7, 1, leave, 1, err, sizeof err) != 0);  /* Second select */
    CHECK(sk_check_steps(enter_ok, 3, f8, 1, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, f9, 1, leave, 1, err, sizeof err) != 0);
  }
  /* A profile byte of $FA or higher in the data */
  for (i = 0; i < 6; i++) {
    CloneStep b2[80];
    memcpy(b2, body, sizeof body);
    b2[10] = (CloneStep)CLONE_W(0x1D, (uint8_t)(0xFA + i), 6);
    CHECK(sk_check_steps(enter_ok, 3, b2, 65, leave, 1, err, sizeof err) != 0);
  }
  /* Apply after 63 bytes, 65 data bytes, no apply, nothing after the apply */
  CHECK(sk_check_steps(enter_ok, 3, body + 1, 64, leave, 1, err, sizeof err) != 0);
  {
    CloneStep b2[80];
    memcpy(b2, body, sizeof body);
    b2[64] = (CloneStep)CLONE_W(0x1D, 0x01, 6);
    b2[65] = (CloneStep)CLONE_W(0x1D, 0xFE, 6);
    CHECK(sk_check_steps(enter_ok, 3, b2, 66, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, body, 64, leave, 1, err, sizeof err) != 0);
    memcpy(b2, body, sizeof body);
    b2[65] = (CloneStep)CLONE_W(0x1D, 0x01, 6);
    CHECK(sk_check_steps(enter_ok, 3, b2, 66, leave, 1, err, sizeof err) != 0);
  }
  /* Data before the select, version select writes only before it */
  {
    static const CloneStep early[] = { CLONE_W(0x1D, 0x01, 6) };
    static const CloneStep sel_ver[] = { CLONE_W(0x1E, 0xE5, 6) };
    CHECK(sk_check_steps(early, 1, NULL, 0, leave, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(sel_ver, 1, NULL, 0, leave, 1, err, sizeof err) == 0);
    CHECK(sk_check_steps(enter_ok, 3, sel_ver, 1, leave, 1, err, sizeof err) != 0);
  }
  /* Exit block: missing, wrong value, the reset value */
  {
    static const CloneStep bad_exit[] = { CLONE_W(0x1F, 0xFB, 6) };
    static const CloneStep bad_exit2[] = { CLONE_W(0x1D, 0xFB, 6) };
    CHECK(sk_check_steps(enter_ok, 3, NULL, 0, NULL, 0, err, sizeof err) != 0 && strstr(err, "exit") != NULL);
    CHECK(sk_check_steps(enter_ok, 3, NULL, 0, bad_exit, 1, err, sizeof err) != 0);
    CHECK(sk_check_steps(enter_ok, 3, NULL, 0, bad_exit2, 1, err, sizeof err) != 0);
  }
}

/* FPGASID */

static void test_fs_keys(void)
{
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  char text[96], err[CLONE_CHIPS_ERR_LEN];
  uint8_t type = 0, variant = 9;
  CloneSetPair pair;
  CHECK(cfg_clone_chip_keys(CHIP_FPGASID, keys, CLONE_CHIPS_MAX_KEYS) == 31);
  CHECK(cfg_clone_chip_supported(CHIP_FPGASID) && cfg_clone_chip_max_sid(CHIP_FPGASID) == 2);
  CHECK(key_of(CHIP_FPGASID, "sid1-quick-type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_FPGASID, "sid2-quick-type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_FPGASID, "sid1-filter")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_FPGASID, "sid2-digifix")->flags & CLONE_KEYF_WRITEONLY);
  CHECK(key_of(CHIP_FPGASID, "fpgasid-id")->flags & CLONE_KEYF_RO);
  CHECK(key_of(CHIP_FPGASID, "stored-b-sid2")->flags & CLONE_KEYF_RO);
  CHECK(cfg_clone_key_find(CHIP_FPGASID, "unique-id", &keys[0]) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_FPGASID, "clock", &keys[0]) == CLONE_KEY_LATER);
  CHECK(cfg_clone_key_find(CHIP_FPGASID, "quick-type", &keys[0]) == CLONE_KEY_UNKNOWN);
  /* Parsing: names, negative numbers, read only */
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-extin=digifix", &pair, err, sizeof err) == 0 && pair.value == 3);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid2-voices=..3", &pair, err, sizeof err) == 0 && pair.value == 3);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-voices=1.3", &pair, err, sizeof err) == 0 && pair.value == 2);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-filter-bias=-3", &pair, err, sizeof err) == 0 && pair.value == -3);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-filter-bias=-9", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-filter-bias=8", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-digifix=-128", &pair, err, sizeof err) == 0 && pair.value == -128);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-digifix=128", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-filter=8580", &pair, err, sizeof err) != 0 && strstr(err, "read only") != NULL);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "fpga-rev=7", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "leds=only-heart", &pair, err, sizeof err) == 0 && pair.value == 2);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "output-mode=one", &pair, err, sizeof err) == 0 && pair.value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-mode=stereo", &pair, err, sizeof err) != 0);
  /* Type requests */
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-quick-type=6581", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 0);
  CHECK(cfg_clone_key_type_sid(pair.key) == 1);
  CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid2-quick-type=8580", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 0);
  CHECK(cfg_clone_key_type_sid(pair.key) == 2);
  /* Formats */
  cfg_clone_key_format_value(key_of(CHIP_FPGASID, "sid1-filter-bias"), -3, text, sizeof text);
  CHECK_STR(text, "-3");
  cfg_clone_key_format_value(key_of(CHIP_FPGASID, "fpgasid-id"), 0xF51D, text, sizeof text);
  CHECK_STR(text, "$F51D");
  cfg_clone_key_format_value(key_of(CHIP_FPGASID, "stored-a-sid1"), 0x7F0A3F, text, sizeof text);
  CHECK_STR(text, "$7F0A3F");
  cfg_clone_key_format_value(key_of(CHIP_FPGASID, "sid1-voices"), 7, text, sizeof text);
  CHECK_STR(text, "none");
  /* Sessions of the keys */
  CHECK(cfg_clone_fs_key_sids(key_of(CHIP_FPGASID, "sid1-extin")) == 1);
  CHECK(cfg_clone_fs_key_sids(key_of(CHIP_FPGASID, "sid2-extin")) == 2);
  CHECK(cfg_clone_fs_key_sids(key_of(CHIP_FPGASID, "leds")) == 3);
  CHECK(cfg_clone_fs_key_sids(key_of(CHIP_FPGASID, "output-mode")) == 1);
  CHECK(cfg_clone_fs_key_sids(key_of(CHIP_FPGASID, "cpld-rev")) == 0);
}

/** Run a FPGASID plan with scripted reads and return the executor result */
static int fs_run(Mock *m, const CloneChipPlan *cp, const int *script, size_t n, uint8_t base, CloneBusResult *res)
{
  mock_init(m);
  mock_reads(m, n, script);
  return run_chip(m, cp, base, res);
}

static void test_fs_plans(void)
{
  /* Frames */
  static const CloneStep want_probe[] = {
    CLONE_W(0x19, 0xEE, 6), CLONE_W(0x1A, 0xAB, 6),
    CLONE_R(0x00, 4), CLONE_EXPECT(0x1D), CLONE_R(0x01, 4), CLONE_EXPECT(0xF5), CLONE_R(0x03, 4),
  };
  static const CloneStep want_leave[] = { CLONE_W(0x19, 0x00, 6), CLONE_W(0x1A, 0x00, 6) };
  static const CloneStep want_cfg1[] = { CLONE_W(0x19, 0x80, 6), CLONE_W(0x1A, 0x65, 6) };
  static const CloneStep want_cfg2[] = { CLONE_W(0x19, 0x82, 6), CLONE_W(0x1A, 0x65, 6) };
  CloneChipPlan cp, wp;
  CloneBusResult res;
  CloneRaw raw;
  Mock m;
  char err[CLONE_CHIPS_ERR_LEN];
  const CloneKey *k;
  CloneSetPair pairs[8];
  size_t i;
  CHECK(cfg_clone_fs_build_probe(NULL, 0, &cp, err, sizeof err) == 0);
  CHECK(STEPS_EQ(cp.enter, cp.n_enter, want_probe) && cp.n_body == 0);
  CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_leave));
  CHECK(check_chip_plan(CHIP_FPGASID, &cp, err, sizeof err) == 0);
  /* Probe frames at B = $00 and B = $20 */
  {
    int script[3] = { 0x1D, 0xF5, 7 };
    CHECK(fs_run(&m, &cp, script, 3, 0x00, &res) == 1);
    CHECK(strstr(m.log, "P2 19:EE@6 1A:AB@6\nF\nR 00@4 -> 1D\nEXPECT 1D\nF\nR 01@4 -> F5\nEXPECT F5\nF\nR 03@4 -> 07\n") != NULL);
    CHECK(strstr(m.log, "# exit\nP2 19:00@6 1A:00@6\n") != NULL);
    CHECK(fs_run(&m, &cp, script, 3, 0x20, &res) == 1);
    CHECK(strstr(m.log, "P2 39:EE@6 3A:AB@6\nF\nR 20@4 -> 1D\nEXPECT 1D\nF\nR 21@4 -> F5\nEXPECT F5\nF\nR 23@4 -> 07\n") != NULL);
  }
  /* Identifier: a wrong id stops in ENTER, EXIT still runs */
  {
    int s1[3] = { 0x1D, 0xF4, 7 };
    int s2[3] = { 0x1C, 0xF5, 7 };
    CHECK(fs_run(&m, &cp, s1, 3, 0x00, &res) == 0 && res.stage == CLONE_STAGE_ENTER && strstr(res.error, "expect failed") != NULL);
    CHECK(strstr(m.log, "# exit\nP2 19:00@6 1A:00@6\n") != NULL);
    CHECK(fs_run(&m, &cp, s2, 3, 0x00, &res) == 0 && res.stage == CLONE_STAGE_ENTER);
  }
  /* Diag keys: registers once, ascending, tags decode */
  {
    const CloneKey *dk[4];
    int script[12];
    int32_t v = 0;
    dk[0] = key_of(CHIP_FPGASID, "fpgasid-id");
    dk[1] = key_of(CHIP_FPGASID, "cpld-rev");
    dk[2] = key_of(CHIP_FPGASID, "pca-rev");
    dk[3] = key_of(CHIP_FPGASID, "stored-a-sid1");
    CHECK(cfg_clone_fs_build_probe(dk, 4, &cp, err, sizeof err) == 0);
    CHECK(cp.n_body == 5);  /* $02 $0D $0F $10 $11, $00 $01 $03 are read in ENTER */
    script[0] = 0x1D; script[1] = 0xF5; script[2] = 7; script[3] = 5; script[4] = 3; script[5] = 0x7F; script[6] = 0x0A; script[7] = 0x3F;
    CHECK(fs_run(&m, &cp, script, 8, 0x00, &res) == 1);
    CHECK(cfg_clone_plan_raw(&cp, 0, res.reads, res.n_reads, &raw, err, sizeof err) == 0);
    CHECK(cfg_clone_key_decode(dk[0], &raw, &v) == 0 && v == 0xF51D);
    CHECK(cfg_clone_key_decode(dk[1], &raw, &v) == 0 && v == 5);
    CHECK(cfg_clone_key_decode(dk[2], &raw, &v) == 0 && v == 3);
    CHECK(cfg_clone_key_decode(dk[3], &raw, &v) == 0 && v == 0x7F0A3F);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "fpga-rev"), &raw, &v) == 0 && v == 7);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "select-pins"), &raw, &v) != 0);
    CHECK(check_chip_plan(CHIP_FPGASID, &cp, err, sizeof err) == 0);
  }
  /* Read session of SID 1 and SID 2 */
  {
    const CloneKey *rk[2];
    rk[0] = key_of(CHIP_FPGASID, "sid1-extin");
    rk[1] = key_of(CHIP_FPGASID, "sid1-voices");
    CHECK(cfg_clone_fs_build_read(1, rk, 2, &cp, err, sizeof err) == 0);
    CHECK(cp.n_enter == N(want_probe) + 2 + 2 && cp.n_body == 2);  /* $1e and $1f */
    CHECK(steps_eq(cp.enter + N(want_probe), 2, want_leave, 2));
    CHECK(steps_eq(cp.enter + N(want_probe) + 2, 2, want_cfg1, 2));
    CHECK(cp.body[0].type == CLONE_STEP_R && cp.body[0].off == 0x1E && cp.body[1].off == 0x1F);
    CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_leave));
    CHECK(check_chip_plan(CHIP_FPGASID, &cp, err, sizeof err) == 0);
    /* Keys of the other SID do not read SID 1 registers */
    CHECK(cfg_clone_fs_build_read(2, rk, 2, &cp, err, sizeof err) != 0);
    rk[0] = key_of(CHIP_FPGASID, "sid2-extin");
    CHECK(cfg_clone_fs_build_read(2, rk, 1, &cp, err, sizeof err) == 0);
    CHECK(steps_eq(cp.enter + N(want_probe) + 2, 2, want_cfg2, 2));
    CHECK(cp.n_body == 1 && cp.body[0].off == 0x1F);
    /* Write only keys have nothing to read */
    rk[0] = key_of(CHIP_FPGASID, "sid1-digifix");
    CHECK(cfg_clone_fs_build_read(1, rk, 1, &cp, err, sizeof err) != 0);
    /* SID 2 cookie is $82 on the bus, at B = $20 its registers are $39 and $3A */
    rk[0] = key_of(CHIP_FPGASID, "sid2-extin");
    CHECK(cfg_clone_fs_build_read(2, rk, 1, &cp, err, sizeof err) == 0);
    {
      int script[5] = { 0x1D, 0xF5, 7, 0x40, 0x33 };
      CHECK(fs_run(&m, &cp, script, 4, 0x20, &res) == 1);
      CHECK(strstr(m.log, "P4 39:00@6 3A:00@6 39:82@6 3A:65@6\n") != NULL);
      CHECK(cfg_clone_plan_raw(&cp, 0, res.reads, res.n_reads, &raw, err, sizeof err) == 0);
      {
        int32_t v = -1;
        CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid2-extin"), &raw, &v) == 0 && v == 1);
        CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-extin"), &raw, &v) != 0);
      }
    }
  }
  /* Image of both SIDs: tags per SID, decode of filter, quick type, bias, voices, leds, output mode */
  memset(&raw, 0, sizeof raw);
  raw_put(&raw, CLONE_TAG_FS_SID(1) + 0x1F, 0xC5);
  raw_put(&raw, CLONE_TAG_FS_SID(1) + 0x1E, 0x89);
  raw_put(&raw, CLONE_TAG_FS_SID(1) + 0x1C, 0x0D);
  raw_put(&raw, CLONE_TAG_FS_SID(2) + 0x1F, 0x00);
  raw_put(&raw, CLONE_TAG_FS_SID(2) + 0x1E, 0x80);
  raw_put(&raw, CLONE_TAG_FS_SID(2) + 0x1C, 0x07);
  {
    int32_t v = -1;
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-quick-type"), &raw, &v) == 0 && v == 1);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid2-quick-type"), &raw, &v) == 0 && v == 0);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-filter"), &raw, &v) == 0 && v == 1);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-crunchy-dac"), &raw, &v) == 0 && v == 0);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-mixed-wave"), &raw, &v) == 0 && v == 1);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-reg-delay"), &raw, &v) == 0 && v == 0);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-readback"), &raw, &v) == 0 && v == 0);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-extin"), &raw, &v) == 0 && v == 3);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-filter-bias"), &raw, &v) == 0 && v == -3);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid2-filter-bias"), &raw, &v) == 0 && v == 7);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-voices"), &raw, &v) == 0 && v == 0);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "output-mode"), &raw, &v) == 0 && v == 1);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "leds"), &raw, &v) == 0 && v == 3);
    raw.have[CLONE_TAG_FS_SID(2) + 0x1E] = 0;  /* No SID 2 read: bit 1 stays 0 */
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "leds"), &raw, &v) == 0 && v == 1);
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-digifix"), &raw, &v) == 0 && v == -1);
    raw.have[CLONE_TAG_FS_SID(1) + 0x1F] = 0;
    CHECK(cfg_clone_key_decode(key_of(CHIP_FPGASID, "sid1-extin"), &raw, &v) != 0);
  }
  /* RMW on $1f and $1e */
  {
    struct { const char *arg; uint8_t old; uint8_t want; } f1f[] = {
      { "sid1-extin=digifix", 0x40, 0xC0 }, { "sid1-readback=always-value", 0xFF, 0xDF },
      { "sid1-crunchy-dac=6581", 0xFF, 0xFD }, { "sid1-mixed-wave=6581", 0xFF, 0xFB },
      { "sid1-reg-delay=6581", 0xFF, 0xF7 },
    };
    struct { const char *arg; uint8_t old; uint8_t want; } f1e[] = {
      { "sid1-voices=..3", 0x09, 0x39 }, { "output-mode=one", 0x01, 0x09 }, { "leds=3", 0x09, 0x89 },
    };
    for (i = 0; i < N(f1f); i++) {
      CloneRaw r2;
      memset(&r2, 0, sizeof r2);
      raw_put(&r2, CLONE_TAG_FS_SID(1) + 0x1F, f1f[i].old);
      CHECK(cfg_clone_parse_pair(CHIP_FPGASID, f1f[i].arg, &pairs[0], err, sizeof err) == 0);
      CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) == 0);
      CHECK(wp.n_body == 4 && wp.body[0].type == CLONE_STEP_R && wp.body[0].off == 0x1F);
      CHECK(wp.body[1].type == CLONE_STEP_EXPECT && wp.body[1].val == f1f[i].old);
      CHECK(wp.body[2].type == CLONE_STEP_W && wp.body[2].off == 0x1F && wp.body[2].val == f1f[i].want);
      CHECK(check_chip_plan(CHIP_FPGASID, &wp, err, sizeof err) == 0);
    }
    for (i = 0; i < N(f1e); i++) {
      CloneRaw r2;
      memset(&r2, 0, sizeof r2);
      raw_put(&r2, CLONE_TAG_FS_SID(1) + 0x1E, f1e[i].old);
      CHECK(cfg_clone_parse_pair(CHIP_FPGASID, f1e[i].arg, &pairs[0], err, sizeof err) == 0);
      CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) == 0);
      CHECK(wp.body[1].type == CLONE_STEP_EXPECT && wp.body[1].val == f1e[i].old);
      CHECK(wp.body[2].type == CLONE_STEP_W && wp.body[2].off == 0x1E && wp.body[2].val == f1e[i].want);
      CHECK(check_chip_plan(CHIP_FPGASID, &wp, err, sizeof err) == 0);
    }
    /* leds = 3 on SID 2 with old $00 gives $80, leds = 1 leaves SID 2 bit 7 clear */
    {
      CloneRaw r2;
      memset(&r2, 0, sizeof r2);
      raw_put(&r2, CLONE_TAG_FS_SID(2) + 0x1E, 0x00);
      CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "leds=3", &pairs[0], err, sizeof err) == 0);
      CHECK(cfg_clone_fs_build_write(2, pairs, 1, &r2, &wp, err, sizeof err) == 0);
      CHECK(wp.body[2].type == CLONE_STEP_W && wp.body[2].off == 0x1E && wp.body[2].val == 0x80);
      CHECK(steps_eq(wp.enter + N(want_probe) + 2, 2, want_cfg2, 2));
      CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "leds=1", &pairs[0], err, sizeof err) == 0);
      raw_put(&r2, CLONE_TAG_FS_SID(2) + 0x1E, 0x80);
      CHECK(cfg_clone_fs_build_write(2, pairs, 1, &r2, &wp, err, sizeof err) == 0 && wp.body[2].val == 0x00);
    }
  }
  /* Bytes of $1c and $1d, write order $1e $1f $1c $1d, verify reads, unverified digifix */
  {
    struct { int v; uint8_t b; } bias[] = { { -3, 0x0D }, { 7, 0x07 }, { -8, 0x08 }, { 0, 0x00 }, { -1, 0x0F } };
    struct { int v; uint8_t b; } dig[] = { { -128, 0x80 }, { 127, 0x7F }, { -1, 0xFF }, { 0, 0x00 } };
    CloneRaw r2;
    char arg[48];
    memset(&r2, 0, sizeof r2);
    for (i = 0; i < N(bias); i++) {
      snprintf(arg, sizeof arg, "sid1-filter-bias=%d", bias[i].v);
      CHECK(cfg_clone_parse_pair(CHIP_FPGASID, arg, &pairs[0], err, sizeof err) == 0);
      CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) == 0);
      CHECK(wp.body[0].type == CLONE_STEP_W && wp.body[0].off == 0x1C && wp.body[0].val == bias[i].b);
    }
    for (i = 0; i < N(dig); i++) {
      snprintf(arg, sizeof arg, "sid1-digifix=%d", dig[i].v);
      CHECK(cfg_clone_parse_pair(CHIP_FPGASID, arg, &pairs[0], err, sizeof err) == 0);
      CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) == 0);
      CHECK(wp.body[0].type == CLONE_STEP_W && wp.body[0].off == 0x1D && wp.body[0].val == dig[i].b);
      CHECK(wp.n_body == 1 && wp.n_reads == 3);  /* No guard and no verify read of $1d */
    }
    raw_put(&r2, CLONE_TAG_FS_SID(1) + 0x1E, 0x09);
    raw_put(&r2, CLONE_TAG_FS_SID(1) + 0x1F, 0xFF);
    CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-digifix=5", &pairs[0], err, sizeof err) == 0);
    CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-filter-bias=2", &pairs[1], err, sizeof err) == 0);
    CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-extin=analog", &pairs[2], err, sizeof err) == 0);
    CHECK(cfg_clone_parse_pair(CHIP_FPGASID, "sid1-voices=none", &pairs[3], err, sizeof err) == 0);
    CHECK(cfg_clone_fs_build_write(1, pairs, 4, &r2, &wp, err, sizeof err) == 0);
    {
      /* r1e e r1f e w1e w1f w1c w1d r1e r1f r1c, in that order */
      size_t b = 0;
      CHECK(wp.body[b].type == CLONE_STEP_R && wp.body[b].off == 0x1E); b += 2;
      CHECK(wp.body[b].type == CLONE_STEP_R && wp.body[b].off == 0x1F); b += 2;
      CHECK(wp.body[b].type == CLONE_STEP_W && wp.body[b].off == 0x1E && wp.body[b].val == 0x79); b++;
      CHECK(wp.body[b].type == CLONE_STEP_W && wp.body[b].off == 0x1F && wp.body[b].val == 0x3F); b++;
      CHECK(wp.body[b].type == CLONE_STEP_W && wp.body[b].off == 0x1C && wp.body[b].val == 0x02); b++;
      CHECK(wp.body[b].type == CLONE_STEP_W && wp.body[b].off == 0x1D && wp.body[b].val == 0x05); b++;
      CHECK(wp.body[b].type == CLONE_STEP_R && wp.body[b].off == 0x1E); b++;
      CHECK(wp.body[b].type == CLONE_STEP_R && wp.body[b].off == 0x1F); b++;
      CHECK(wp.body[b].type == CLONE_STEP_R && wp.body[b].off == 0x1C); b++;
      CHECK(b == wp.n_body);
    }
    /* Verify from phase 1 reads: digifix is unverified, the others compare */
    {
      uint8_t reads[16] = { 0x1D, 0xF5, 7, 0x09, 0xFF, 0x79, 0x3F, 0x02 };
      int result[4];
      int32_t actual[4];
      CloneRaw vr;
      CHECK(cfg_clone_plan_raw(&wp, 1, reads, 8, &vr, err, sizeof err) == 0);
      CHECK(cfg_clone_verify_raw(&vr, pairs, 4, result, actual, err, sizeof err) == 0);
      CHECK(result[0] == CLONE_VERIFY_UNVERIFIED && result[1] == CLONE_VERIFY_OK);
      CHECK(result[2] == CLONE_VERIFY_OK && result[3] == CLONE_VERIFY_OK);
      reads[7] = 0x03;
      CHECK(cfg_clone_plan_raw(&wp, 1, reads, 8, &vr, err, sizeof err) == 0);
      CHECK(cfg_clone_verify_raw(&vr, pairs, 4, result, actual, err, sizeof err) == 0);
      CHECK(result[1] == CLONE_VERIFY_MISMATCH && actual[1] == 3);
    }
    /* The guard read stops a write when a chip changed between sessions */
    {
      int script[16] = { 0x1D, 0xF5, 7, 0x0B, 0xFF };
      CHECK(fs_run(&m, &wp, script, 5, 0x00, &res) == 0 && res.stage == CLONE_STAGE_BODY);
      CHECK(strstr(res.error, "expect failed") != NULL);
      CHECK(strstr(m.log, "1E:79") == NULL);
      CHECK(strstr(m.log, "# exit\nP2 19:00@6 1A:00@6\n") != NULL);
    }
  }
  /* Refusals of the builder: type keys, read only keys, a missing old byte, wrong chip key */
  {
    CloneRaw r2;
    memset(&r2, 0, sizeof r2);
    pairs[0].key = key_of(CHIP_FPGASID, "sid1-quick-type"); pairs[0].value = 1;
    CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) != 0);
    pairs[0].key = key_of(CHIP_FPGASID, "sid1-filter"); pairs[0].value = 1;
    CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) != 0);
    pairs[0].key = key_of(CHIP_FPGASID, "sid1-extin"); pairs[0].value = 1;
    CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) != 0 && strstr(err, "not read") != NULL);
    pairs[0].key = key_of(CHIP_SKPICO, "panning"); pairs[0].value = 1;
    CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) != 0);
    pairs[0].key = key_of(CHIP_FPGASID, "sid2-extin"); pairs[0].value = 1;
    CHECK(cfg_clone_fs_build_write(1, pairs, 1, &r2, &wp, err, sizeof err) != 0 && strstr(err, "no key") != NULL);
    CHECK(cfg_clone_fs_build_write(3, pairs, 1, &r2, &wp, err, sizeof err) != 0);
  }
  /* Revision rule: SID 2 keys, SID 2 type and a leds value with bit 1 below revision 7 */
  {
    CloneSetPair t2, r2, r1;
    t2.key = key_of(CHIP_FPGASID, "sid2-quick-type"); t2.value = 0;
    r2.key = key_of(CHIP_FPGASID, "sid2-extin"); r2.value = 1;
    r1.key = key_of(CHIP_FPGASID, "leds"); r1.value = 2;
    CHECK(cfg_clone_fs_check_rev(&t2, 1, NULL, 0, 6, err, sizeof err) != 0 && strstr(err, "revision 7") != NULL);
    CHECK(cfg_clone_fs_check_rev(NULL, 0, &r2, 1, 6, err, sizeof err) != 0);
    CHECK(cfg_clone_fs_check_rev(NULL, 0, &r1, 1, 6, err, sizeof err) != 0 && strstr(err, "SID 2") != NULL);
    r1.value = 3;
    CHECK(cfg_clone_fs_check_rev(NULL, 0, &r1, 1, 6, err, sizeof err) != 0);
    r1.value = 1;
    CHECK(cfg_clone_fs_check_rev(NULL, 0, &r1, 1, 6, err, sizeof err) == 0);
    t2.key = key_of(CHIP_FPGASID, "sid1-quick-type");
    CHECK(cfg_clone_fs_check_rev(&t2, 1, NULL, 0, 6, err, sizeof err) == 0);
    t2.key = key_of(CHIP_FPGASID, "sid2-quick-type");
    CHECK(cfg_clone_fs_check_rev(&t2, 1, &r2, 1, 7, err, sizeof err) == 0);
    CHECK(cfg_clone_fs_check_rev(&t2, 1, &r2, 1, 9, err, sizeof err) == 0);
  }
  /* Exit block on every read and write plan of every key and value, both SIDs */
  {
    const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
    size_t n = cfg_clone_chip_keys(CHIP_FPGASID, keys, CLONE_CHIPS_MAX_KEYS);
    CloneRaw r2;
    int s;
    memset(&r2, 0, sizeof r2);
    for (s = 1; s <= 2; s++) {
      raw_put(&r2, CLONE_TAG_FS_SID(s) + 0x1E, 0x09);
      raw_put(&r2, CLONE_TAG_FS_SID(s) + 0x1F, 0xA5);
      raw_put(&r2, CLONE_TAG_FS_SID(s) + 0x1C, 0x03);
    }
    CHECK(cfg_clone_fs_build_probe(keys, n, &cp, err, sizeof err) == 0);
    CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_leave) && check_chip_plan(CHIP_FPGASID, &cp, err, sizeof err) == 0);
    for (i = 0; i < n; i++) {
      CloneSetPair p;
      int32_t v;
      for (s = 1; s <= 2; s++) {
        if (cfg_clone_fs_key_sids(keys[i]) & (1 << (s - 1))) {
          if (!(keys[i]->flags & CLONE_KEYF_WRITEONLY)) {
            CHECK(cfg_clone_fs_build_read(s, &keys[i], 1, &cp, err, sizeof err) == 0);
            CHECK(STEPS_EQ(cp.exit, cp.n_exit, want_leave) && check_chip_plan(CHIP_FPGASID, &cp, err, sizeof err) == 0);
          }
        }
      }
      if (keys[i]->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE) || !cfg_clone_fs_key_sids(keys[i])) continue;
      p.key = keys[i];
      for (v = keys[i]->min; v <= keys[i]->max; v++) {
        p.value = v;
        for (s = 1; s <= 2; s++) {
          if (!(cfg_clone_fs_key_sids(keys[i]) & (1 << (s - 1)))) continue;
          if (cfg_clone_fs_build_write(s, &p, 1, &r2, &wp, err, sizeof err) != 0) {
            CHECK(0 && "fpgasid write plan builds");
            continue;
          }
          checks++;
          CHECK(STEPS_EQ(wp.exit, wp.n_exit, want_leave));
          CHECK(check_chip_plan(CHIP_FPGASID, &wp, err, sizeof err) == 0);
        }
      }
    }
  }
  /* The generic builders refuse FPGASID */
  k = key_of(CHIP_FPGASID, "sid1-extin");
  CHECK(cfg_clone_build_read(CHIP_FPGASID, &k, 1, &cp, err, sizeof err) != 0);
  pairs[0].key = k; pairs[0].value = 0;
  memset(&raw, 0, sizeof raw);
  CHECK(cfg_clone_build_write(CHIP_FPGASID, pairs, 1, &raw, &wp, err, sizeof err) != 0);
}

/** Check a FPGASID plan made of steps */
static int fs_check_steps(const CloneStep *enter, size_t ne, const CloneStep *body, size_t nb,
                          const CloneStep *exit, size_t nx, char *err, size_t cap)
{
  CloneBusPlan p = make_plan(enter, ne, body, nb, exit, nx);
  return cfg_clone_check_plan(CHIP_FPGASID, &p, err, cap);
}

static void test_fs_whitelist(void)
{
  /* No flash mode, no write outside the config mode, $1e and $1f guards */
  static const CloneStep leave[] = { CLONE_W(0x19, 0x00, 6), CLONE_W(0x1A, 0x00, 6) };
  static const CloneStep cfg1[] = { CLONE_W(0x19, 0x80, 6), CLONE_W(0x1A, 0x65, 6) };
  static const CloneStep cfg2[] = { CLONE_W(0x19, 0x82, 6), CLONE_W(0x1A, 0x65, 6) };
  static const CloneStep diag[] = { CLONE_W(0x19, 0xEE, 6), CLONE_W(0x1A, 0xAB, 6) };
  char err[CLONE_CHIPS_ERR_LEN];
  CHECK(fs_check_steps(cfg1, 2, NULL, 0, leave, 2, err, sizeof err) == 0);
  CHECK(fs_check_steps(cfg2, 2, NULL, 0, leave, 2, err, sizeof err) == 0);
  CHECK(fs_check_steps(diag, 2, NULL, 0, leave, 2, err, sizeof err) == 0);
  {
    static const CloneStep a5[] = { CLONE_W(0x19, 0xA5, 6), CLONE_W(0x1A, 0x65, 6) };
    static const CloneStep f7[] = { CLONE_W(0x19, 0x80, 6), CLONE_W(0x1A, 0xF7, 6) };
    static const CloneStep both[] = { CLONE_W(0x19, 0xA5, 6), CLONE_W(0x1A, 0xF7, 6) };
    static const CloneStep c1[] = { CLONE_W(0x19, 0x81, 6), CLONE_W(0x1A, 0x65, 6) };
    static const CloneStep c2[] = { CLONE_W(0x19, 0x80, 6), CLONE_W(0x1A, 0xAB, 6) };
    static const CloneStep c3[] = { CLONE_W(0x19, 0x80, 6), CLONE_W(0x1F, 0x00, 6), CLONE_W(0x1A, 0x65, 6) };
    static const CloneStep c4[] = { CLONE_W(0x1A, 0x65, 6) };
    static const CloneStep c5[] = { CLONE_W(0x19, 0x80, 6), CLONE_W(0x19, 0x80, 6), CLONE_W(0x1A, 0x65, 6) };
    CHECK(fs_check_steps(a5, 2, NULL, 0, leave, 2, err, sizeof err) != 0 && strstr(err, "flash") != NULL);
    CHECK(fs_check_steps(f7, 2, NULL, 0, leave, 2, err, sizeof err) != 0 && strstr(err, "flash") != NULL);
    CHECK(fs_check_steps(NULL, 0, both, 2, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(c1, 2, NULL, 0, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(c2, 2, NULL, 0, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(c3, 3, NULL, 0, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(c4, 1, NULL, 0, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(c5, 3, NULL, 0, leave, 2, err, sizeof err) != 0);
  }
  /* Config registers outside the config mode, other registers inside it */
  {
    static const CloneStep w1c[] = { CLONE_W(0x1C, 0x03, 6) };
    static const CloneStep w00[] = { CLONE_W(0x00, 0x03, 6) };
    static const CloneStep wb[] = { CLONE_W(0x1B, 0x03, 6) };
    static const CloneStep w1c_big[] = { CLONE_W(0x1C, 0x10, 6) };
    CHECK(fs_check_steps(NULL, 0, w1c, 1, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(diag, 2, w1c, 1, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(cfg1, 2, w1c, 1, leave, 2, err, sizeof err) == 0);
    CHECK(fs_check_steps(cfg1, 2, w1c_big, 1, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(cfg1, 2, w00, 1, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(cfg1, 2, wb, 1, leave, 2, err, sizeof err) != 0);
  }
  /* $1e keeps bits 2..0 of the guarded old byte, $1f keeps bit 0, both need a guard */
  {
    static const CloneStep g1e_ok[] = { CLONE_R(0x1E, 4), CLONE_EXPECT(0x09), CLONE_W(0x1E, 0x39, 6) };
    static const CloneStep g1e_bad[] = { CLONE_R(0x1E, 4), CLONE_EXPECT(0x09), CLONE_W(0x1E, 0x38, 6) };
    static const CloneStep g1e_none[] = { CLONE_W(0x1E, 0x39, 6) };
    static const CloneStep g1f_ok[] = { CLONE_R(0x1F, 4), CLONE_EXPECT(0x41), CLONE_W(0x1F, 0xC1, 6) };
    static const CloneStep g1f_bad[] = { CLONE_R(0x1F, 4), CLONE_EXPECT(0x41), CLONE_W(0x1F, 0xC0, 6) };
    static const CloneStep g1f_none[] = { CLONE_W(0x1F, 0x3F, 6) };
    static const CloneStep g1f_cross[] = { CLONE_R(0x1E, 4), CLONE_EXPECT(0x41), CLONE_W(0x1F, 0xC0, 6) };
    CHECK(fs_check_steps(cfg1, 2, g1e_ok, 3, leave, 2, err, sizeof err) == 0);
    CHECK(fs_check_steps(cfg1, 2, g1e_bad, 3, leave, 2, err, sizeof err) != 0 && strstr(err, "stereo") != NULL);
    CHECK(fs_check_steps(cfg1, 2, g1e_none, 1, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(cfg1, 2, g1f_ok, 3, leave, 2, err, sizeof err) == 0);
    CHECK(fs_check_steps(cfg1, 2, g1f_bad, 3, leave, 2, err, sizeof err) != 0 && strstr(err, "CLONE_SET_SIDTYPE") != NULL);
    CHECK(fs_check_steps(cfg1, 2, g1f_none, 1, leave, 2, err, sizeof err) != 0);
    CHECK(fs_check_steps(cfg1, 2, g1f_cross, 3, leave, 2, err, sizeof err) != 0);
  }
  /* Exit block: missing or other than the two zero writes */
  {
    static const CloneStep bad_exit[] = { CLONE_W(0x19, 0x00, 6) };
    static const CloneStep bad_exit2[] = { CLONE_W(0x1A, 0x00, 6), CLONE_W(0x19, 0x00, 6) };
    CHECK(fs_check_steps(cfg1, 2, NULL, 0, NULL, 0, err, sizeof err) != 0 && strstr(err, "exit") != NULL);
    CHECK(fs_check_steps(cfg1, 2, NULL, 0, bad_exit, 1, err, sizeof err) != 0);
    CHECK(fs_check_steps(cfg1, 2, NULL, 0, bad_exit2, 2, err, sizeof err) != 0);
  }
}

/* BackSID */

static void test_bs_plans(void)
{
  static const CloneStep want_body[] = {
    CLONE_W(0x1B, 0x03, 6), CLONE_MS(33), CLONE_R(0x1F, 6),
    CLONE_W(0x1B, 0x03, 6), CLONE_MS(33), CLONE_R(0x1F, 6),
    CLONE_W(0x1B, 0x03, 6), CLONE_MS(33), CLONE_R(0x1F, 6),
    CLONE_W(0x1B, 0x03, 6), CLONE_MS(33), CLONE_R(0x1F, 6),
  };
  const CloneKey *filter = key_of(CHIP_BACKSID, "filter");
  const CloneKey *fw = key_of(CHIP_BACKSID, "fw-version");
  const CloneKey *hw = key_of(CHIP_BACKSID, "hw-rev");
  const CloneKey *both[2];
  CloneChipPlan cp;
  CloneBusResult res;
  CloneRaw raw;
  Mock m;
  CloneSetPair pair;
  char err[CLONE_CHIPS_ERR_LEN], text[96];
  uint8_t type = 0, variant = 9;
  int32_t v = 0;
  CHECK(cfg_clone_chip_keys(CHIP_BACKSID, both, 2) == 3);
  CHECK(cfg_clone_chip_supported(CHIP_BACKSID) && cfg_clone_chip_max_sid(CHIP_BACKSID) == 1);
  CHECK(filter->flags & CLONE_KEYF_TYPE && fw->flags & CLONE_KEYF_RO && hw->flags & CLONE_KEYF_RO);
  /* Four tries of the filter read, no exit block */
  CHECK(cfg_clone_build_read(CHIP_BACKSID, &filter, 1, &cp, err, sizeof err) == 0);
  CHECK(cp.n_enter == 0 && cp.n_exit == 0 && STEPS_EQ(cp.body, cp.n_body, want_body));
  CHECK(check_chip_plan(CHIP_BACKSID, &cp, err, sizeof err) == 0);
  {
    /* The wire frames at B = $00 */
    int script[4] = { 0, 0, 0, 0 };
    mock_init(&m);
    mock_reads(&m, 4, script);
    CHECK(run_chip(&m, &cp, 0x00, &res) == 1);
    CHECK(strstr(m.log, "# body\nP1 1B:03@6\nF\nS38\nF\nR 1F@6 -> 00\n") != NULL);
    CHECK(strstr(m.log, "# exit") == NULL);
  }
  /* Decode like the firmware: two equal replies in a row, at most 2 */
  {
    struct { int r[4]; int want; } cases[] = {
      { { 0, 0, 0, 0 }, 0 }, { { 2, 2, 0, 0 }, 2 }, { { 1, 1, 0, 0 }, 1 }, { { 0, 2, 2, 0 }, 2 },
      { { 0, 2, 0, 2 }, -1 }, { { 3, 3, 3, 3 }, -1 }, { { 0xFF, 0xFF, 0xFF, 0xFF }, -1 }, { { 2, 0, 0, 2 }, 0 },
    };
    size_t i;
    for (i = 0; i < N(cases); i++) {
      uint8_t reads[4];
      int j;
      for (j = 0; j < 4; j++) reads[j] = (uint8_t)cases[i].r[j];
      CHECK(cfg_clone_plan_raw(&cp, 0, reads, 4, &raw, err, sizeof err) == 0);
      CHECK(cfg_clone_bs_filter(&raw) == cases[i].want);
      CHECK(cfg_clone_key_decode(filter, &raw, &v) == 0 && v == cases[i].want);
    }
    {
      uint8_t reads[4] = { 1, 1, 0, 0 };
      cfg_clone_plan_raw(&cp, 0, reads, 4, &raw, err, sizeof err);
      cfg_clone_key_decode(filter, &raw, &v);
      cfg_clone_key_format_value(filter, v, text, sizeof text);
      CHECK_STR(text, "mixed");
      reads[1] = 2; reads[2] = 0; reads[3] = 2;
      cfg_clone_plan_raw(&cp, 0, reads, 4, &raw, err, sizeof err);
      cfg_clone_key_decode(filter, &raw, &v);
      cfg_clone_key_format_value(filter, v, text, sizeof text);
      CHECK_STR(text, "unknown");
    }
  }
  /* Version and hardware revision: indexes $40 $41 $42 and $45 */
  both[0] = fw; both[1] = hw;
  CHECK(cfg_clone_build_read(CHIP_BACKSID, both, 2, &cp, err, sizeof err) == 0);
  CHECK(cp.n_body == 12 && cp.body[0].val == 0x40 && cp.body[3].val == 0x41 && cp.body[6].val == 0x42 && cp.body[9].val == 0x45);
  CHECK(check_chip_plan(CHIP_BACKSID, &cp, err, sizeof err) == 0);
  {
    uint8_t reads[4] = { 2, 5, 1, 0x0A };
    CHECK(cfg_clone_plan_raw(&cp, 0, reads, 4, &raw, err, sizeof err) == 0);
    CHECK(cfg_clone_key_decode(fw, &raw, &v) == 0 && v == ((2 << 16) | (5 << 8) | 1));
    cfg_clone_key_format_value(fw, v, text, sizeof text);
    CHECK_STR(text, "2.5.1");
    CHECK(cfg_clone_key_decode(hw, &raw, &v) == 0 && v == 0x0A);
  }
  /* Type requests, mixed is display only */
  CHECK(cfg_clone_parse_pair(CHIP_BACKSID, "filter=6581", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 3 && variant == 0);
  CHECK(cfg_clone_parse_pair(CHIP_BACKSID, "filter=8580", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_route_type(pair.key, pair.value, -1, &type, &variant, err, sizeof err) == 0 && type == 2 && variant == 0);
  CHECK(cfg_clone_key_type_sid(pair.key) == 1);
  CHECK(cfg_clone_parse_pair(CHIP_BACKSID, "filter=mixed", &pair, err, sizeof err) != 0 && strstr(err, "display only") != NULL);
  CHECK(cfg_clone_route_type(filter, 1, -1, &type, &variant, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_BACKSID, "fw-version=1", &pair, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_BACKSID, "hw-rev=1", &pair, err, sizeof err) != 0);
  /* No raw write exists */
  pair.key = filter; pair.value = 0;
  memset(&raw, 0, sizeof raw);
  CHECK(cfg_clone_build_write(CHIP_BACKSID, &pair, 1, &raw, &cp, err, sizeof err) != 0);
}

static void test_bs_whitelist(void)
{
  /* Register $01 and every index outside the whitelist, writes to $1c $1d $1e */
  char err[CLONE_CHIPS_ERR_LEN];
  unsigned idx;
  {
    static const CloneStep ok[] = { CLONE_W(0x1B, 0x03, 6), CLONE_MS(33), CLONE_R(0x1F, 6) };
    CloneBusPlan p = make_plan(NULL, 0, ok, N(ok), NULL, 0);
    CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) == 0);
  }
  for (idx = 0; idx < 256; idx++) {
    CloneStep s[1];
    CloneBusPlan p;
    int allowed = (idx == 0x03 || idx == 0x40 || idx == 0x41 || idx == 0x42 || idx == 0x45);
    s[0] = (CloneStep)CLONE_W(0x1B, (uint8_t)idx, 6);
    p = make_plan(NULL, 0, s, 1, NULL, 0);
    CHECK((cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) == 0) == allowed);
  }
  {
    static const CloneStep w1c[] = { CLONE_W(0x1C, 0x00, 6) };
    static const CloneStep w1d[] = { CLONE_W(0x1D, 0xB5, 6) };
    static const CloneStep w1e[] = { CLONE_W(0x1E, 0x1D, 6) };
    static const CloneStep w01[] = { CLONE_W(0x01, 0x00, 6) };
    static const CloneStep ex[] = { CLONE_W(0x1D, 0x00, 6) };
    CloneBusPlan p;
    p = make_plan(NULL, 0, w1c, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) != 0);
    p = make_plan(NULL, 0, w1d, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) != 0);
    p = make_plan(NULL, 0, w1e, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) != 0);
    p = make_plan(NULL, 0, w01, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) != 0);
    p = make_plan(w1c, 1, NULL, 0, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) != 0);
    p = make_plan(NULL, 0, NULL, 0, ex, 1); CHECK(cfg_clone_check_plan(CHIP_BACKSID, &p, err, sizeof err) != 0);
  }
}

static void test_new_chip_dry_run(void)
{
  /* Dry run text of the SKPico read plan and key list text */
  static char text[32768];
  const CloneKey *k = key_of(CHIP_SKPICO, "sid1-type");
  CloneChipPlan cp;
  CloneBusPlan view;
  char err[CLONE_CHIPS_ERR_LEN];
  int len;
  CHECK(cfg_clone_build_read(CHIP_SKPICO, &k, 1, &cp, err, sizeof err) == 0);
  cfg_clone_plan_view(&cp, &view);
  cfg_clone_dry_run(&view, 0x00, text, sizeof text);
  CHECK(strstr(text, "# enter\nPACKET 2\n  1F:FF c6\n  1D:FA c6\nDELAY 10\n") != NULL);
  CHECK(strstr(text, "READ 1D c4\nEXPECT 53\n") != NULL && strstr(text, "# exit\nPACKET 1\n  1F:FD c6\n") != NULL);
  len = cfg_clone_format_keys(text, sizeof text, CHIP_SKPICO);
  CHECK(len > 0 && (size_t)len < sizeof text);
  CHECK(strstr(text, "SKPico (--clone-chip skpico)") != NULL && strstr(text, "fm-volume") != NULL);
  CHECK(strstr(text, "sid1-volume") != NULL && strstr(text, "read only on U64") == NULL);
  CHECK(strstr(text, "fmopl fm-passive; U64 firmware: 6581 8580 8580-digiboost none 6581-pst 8580-pst 8580-boost-pst\n") != NULL);
  CHECK(strstr(text, "fw-version") != NULL && strstr(text, "values: text\n") != NULL);
  CHECK(strstr(text, "sid2-address") == NULL);
  len = cfg_clone_format_keys(text, sizeof text, CHIP_FPGASID);
  CHECK(strstr(text, "FPGASID (--clone-chip fpgasid)") != NULL && strstr(text, "sid2-quick-type") != NULL);
  CHECK(strstr(text, "[write only]") != NULL && strstr(text, "-8..7") != NULL && strstr(text, "all .23 1.3 ..3 12. .2. 1.. none") != NULL);
  len = cfg_clone_format_keys(text, sizeof text, CHIP_BACKSID);
  CHECK(strstr(text, "BackSID (--clone-chip backsid)") != NULL && strstr(text, "major.minor.patch") != NULL);
  len = cfg_clone_format_keys(text, sizeof text, 0);
  CHECK(len > 0 && (size_t)len < sizeof text && strstr(text, "PDSID") != NULL && strstr(text, "BackSID") != NULL);
  /* Assumed images */
  {
    CloneRaw raw;
    cfg_clone_assumed_raw(CHIP_FPGASID, &raw);
    CHECK(raw.val[0x03] == 7);
    cfg_clone_assumed_raw(CHIP_SKPICO, &raw);
    CHECK(raw.u64fw == 0 && raw.val[3] == 14 && raw.val[10] == 0 && raw.val[11] == 14 && raw.val[8] == 3);
    cfg_clone_assumed_raw_line(CHIP_SKPICO, 1, &raw);
    CHECK(raw.u64fw == 1 && raw.val[10] == 14 && raw.val[11] == 14);
  }
}

/** Parse a sid2-type pair, 0 or -1 */
static int sk_sid2_pair(const char *value, CloneSetPair *pair)
{
  char arg[48], err[CLONE_CHIPS_ERR_LEN];
  snprintf(arg, sizeof arg, "sid2-type=%s", value);
  memset(pair, 0, sizeof *pair);
  return cfg_clone_parse_pair(CHIP_SKPICO, arg, pair, err, sizeof err);
}

static void test_sk_u64_sid2(void)
{
  static const char * const u64_names[] = { "6581", "8580", "8580-digiboost", "none", "6581-pst", "8580-pst", "8580-boost-pst" };
  static const char * const reg_names[] = { "6581", "8580", "8580-digiboost", "none", "fmopl", "fm-passive" };
  const CloneKey *k = key_of(CHIP_SKPICO, "sid2-type");
  CloneSetPair pair, pairs[2], out_t[CLONE_CHIPS_MAX_KEYS], out_r[CLONE_CHIPS_MAX_KEYS];
  CloneRaw u64, reg;
  CloneChipPlan wp;
  char err[CLONE_CHIPS_ERR_LEN], text[96];
  size_t nt = 9, nr = 9, i;
  int v;
  cfg_clone_assumed_raw_line(CHIP_SKPICO, 1, &u64);
  cfg_clone_assumed_raw_line(CHIP_SKPICO, 0, &reg);
  /* Names and numbers of both lines parse, get output is valid set input */
  for (i = 0; i < N(u64_names); i++) {
    CHECK(sk_sid2_pair(u64_names[i], &pair) == 0 && pair.value == (int32_t)i);
    cfg_clone_key_format_value_ex(k, (int32_t)i, 1, text, sizeof text);
    CHECK_STR(text, u64_names[i]);
    CHECK(cfg_clone_pair_line_check(&pair, 1, err, sizeof err) == 0);
    CHECK(pair.line == (i >= 4 ? CLONE_NAMES_U64 : CLONE_NAMES_ANY));
    CHECK(cfg_clone_pair_needs_u64(&pair) == (i >= 3));
  }
  for (i = 0; i < N(reg_names); i++) {
    CHECK(sk_sid2_pair(reg_names[i], &pair) == 0 && pair.value == (int32_t)i);
    CHECK((cfg_clone_pair_line_check(&pair, 0, err, sizeof err) == 0) == (i != 3 && i != 5));
  }
  CHECK(sk_sid2_pair("6581-PST", &pair) == 0 && pair.value == 4 && pair.line == CLONE_NAMES_U64);
  CHECK(sk_sid2_pair("pst-6581", &pair) != 0);
  CHECK(sk_sid2_pair("7", &pair) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-type=7", &pair, err, sizeof err) != 0 && strstr(err, "0..6") != NULL);
  /* A U64 name is refused on the regular line */
  for (v = 4; v <= 6; v++) {
    CHECK(sk_sid2_pair(u64_names[v], &pair) == 0);
    CHECK(cfg_clone_pair_line_check(&pair, 0, err, sizeof err) != 0 && strstr(err, "U64 firmware only") != NULL);
    CHECK(strstr(err, u64_names[v]) != NULL);
  }
  CHECK(sk_sid2_pair("6", &pair) == 0 && cfg_clone_pair_needs_u64(&pair));
  CHECK(cfg_clone_pair_line_check(&pair, 0, err, sizeof err) != 0 && strstr(err, "U64 firmware only") != NULL);
  /* FMOpl by name is refused on the U64 line, a bare 4 or 5 is pseudo stereo there */
  CHECK(sk_sid2_pair("fmopl", &pair) == 0);
  CHECK(cfg_clone_pair_line_check(&pair, 1, err, sizeof err) != 0);
  CHECK(strstr(err, "FMOpl is not available on Ultimate64 firmware") != NULL);
  CHECK(sk_sid2_pair("fm-passive", &pair) == 0);
  CHECK(cfg_clone_pair_line_check(&pair, 1, err, sizeof err) != 0 && strstr(err, "FMOpl is not available") != NULL);
  for (v = 4; v <= 5; v++) {
    char num[4];
    snprintf(num, sizeof num, "%d", v);
    CHECK(sk_sid2_pair(num, &pair) == 0 && pair.line == CLONE_NAMES_ANY);
    CHECK(cfg_clone_pair_line_check(&pair, 1, err, sizeof err) == 0);
  }
  /* Split: U64 values 0..2 stay type steps, 3..6 become profile writes */
  for (v = 0; v <= 6; v++) {
    CHECK(sk_sid2_pair(u64_names[v], &pair) == 0);
    CHECK(cfg_clone_sk_split(&pair, 1, NULL, 0, 1, out_t, &nt, out_r, &nr, err, sizeof err) == 0);
    CHECK(nt == (v < 3 ? 1u : 0u) && nr == (v < 3 ? 0u : 1u));
    if (v < 3) {
      uint8_t type = 0, variant = 9;
      CHECK(cfg_clone_route_type(out_t[0].key, out_t[0].value, -1, &type, &variant, err, sizeof err) == 0);
      CHECK(type == (v == 0 ? 3 : 2) && variant == (v == 2 ? 1 : 0));
      /* A type step value is never written with the profile */
      CHECK(cfg_clone_build_write(CHIP_SKPICO, &pair, 1, &u64, &wp, err, sizeof err) != 0);
    } else {
      size_t j;
      CHECK(cfg_clone_build_write(CHIP_SKPICO, out_r, 1, &u64, &wp, err, sizeof err) == 0);
      for (j = 0; j < 64; j++) CHECK(wp.body[j].val == (j == 8 ? v : u64.val[j]));
      CHECK(wp.body[64].val == 0xFE && check_chip_plan(CHIP_SKPICO, &wp, err, sizeof err) == 0);
      /* Regular line never writes the type byte */
      CHECK(cfg_clone_build_write(CHIP_SKPICO, out_r, 1, &reg, &wp, err, sizeof err) != 0);
    }
  }
  /* Regular line: fmopl is a type step */
  CHECK(sk_sid2_pair("fmopl", &pair) == 0);
  CHECK(cfg_clone_sk_split(&pair, 1, NULL, 0, 0, out_t, &nt, out_r, &nr, err, sizeof err) == 0 && nt == 1 && nr == 0);
  CHECK(cfg_clone_build_write(CHIP_SKPICO, &pair, 1, &reg, &wp, err, sizeof err) != 0);
  /* SID 1 type is never written with the profile */
  memset(&pair, 0, sizeof pair);
  pair.key = key_of(CHIP_SKPICO, "sid1-type"); pair.value = 3;
  CHECK(cfg_clone_build_write(CHIP_SKPICO, &pair, 1, &u64, &wp, err, sizeof err) != 0);
  /* Type, profile type and raw key together, a refusal covers the whole set */
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid1-type=8580", &pairs[0], err, sizeof err) == 0);
  CHECK(sk_sid2_pair("8580-pst", &pairs[1]) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "panning=2", &pair, err, sizeof err) == 0);
  CHECK(cfg_clone_sk_split(pairs, 2, &pair, 1, 1, out_t, &nt, out_r, &nr, err, sizeof err) == 0);
  CHECK(nt == 1 && nr == 2 && out_t[0].key == pairs[0].key && out_r[0].key == k && out_r[1].key == pair.key);
  CHECK(cfg_clone_build_write(CHIP_SKPICO, out_r, nr, &u64, &wp, err, sizeof err) == 0);
  CHECK(wp.body[8].val == 5 && wp.body[12].val == 2 && wp.body[0].val == u64.val[0]);
  CHECK(cfg_clone_sk_split(pairs, 2, &pair, 1, 0, out_t, &nt, out_r, &nr, err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "fm-volume=2", &pair, err, sizeof err) == 0 && cfg_clone_pair_needs_u64(&pair));
  CHECK(cfg_clone_sk_split(NULL, 0, &pair, 1, 0, out_t, &nt, out_r, &nr, err, sizeof err) != 0);
  /* A profile type byte above 6 stops a write on the U64 line */
  CHECK(sk_sid2_pair("none", &pair) == 0);
  u64.val[8] = 7;
  CHECK(cfg_clone_build_write(CHIP_SKPICO, &pair, 1, &u64, &wp, err, sizeof err) != 0);
  /* Verify and print of a profile type */
  {
    int result[1];
    int32_t actual[1];
    u64.val[8] = 6;
    CHECK(sk_sid2_pair("8580-boost-pst", &pair) == 0);
    CHECK(cfg_clone_verify_raw(&u64, &pair, 1, result, actual, err, sizeof err) == 0 && result[0] == CLONE_VERIFY_OK);
    cfg_clone_key_format_raw(k, &u64, text, sizeof text);
    CHECK_STR(text, "8580-boost-pst");
  }
}

static void test_sk_warnings(void)
{
  CloneRaw raw;
  int v, u64;
  for (u64 = 0; u64 <= 1; u64++) {
    cfg_clone_assumed_raw_line(CHIP_SKPICO, u64, &raw);
    for (v = 0; v <= 6; v++) {
      unsigned pst = (u64 && v >= 4) ? CLONE_SK_WARN_PST : 0;
      raw.val[8] = (uint8_t)v;
      CHECK(cfg_clone_sk_warnings(&raw, 0) == pst);
      CHECK(cfg_clone_sk_warnings(&raw, 1) == (pst | (v == 3 ? CLONE_SK_WARN_SID2_NONE : 0)));
    }
  }
  raw.val[8] = 3; raw.have[8] = 0;
  CHECK(cfg_clone_sk_warnings(&raw, 1) == 0);
  CHECK_STR(cfg_clone_sk_warning_text(CLONE_SK_WARN_PST), "pseudo stereo in one socket uses a single output channel only");
  CHECK(strstr(cfg_clone_sk_warning_text(CLONE_SK_WARN_SID2_NONE), "reach SID 1") != NULL);
}

static void test_sk_profile_type(void)
{
  static const char * const profile[] = { "none", "6581-pst", "8580-pst", "8580-boost-pst" };
  static const char * const command[] = { "6581", "8580", "8580-digiboost" };
  CloneSetPair type[1], raw[1], types[CLONE_CHIPS_MAX_KEYS], raws[CLONE_CHIPS_MAX_KEYS];
  char err[CLONE_CHIPS_ERR_LEN];
  size_t n_type, n_raw, i;
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "sid2-volume=3", &raw[0], err, sizeof err) == 0);
  for (i = 0; i < N(profile); i++) {
    CHECK(sk_sid2_pair(profile[i], &type[0]) == 0);
    CHECK(cfg_clone_sk_split(type, 1, raw, 1, 1, types, &n_type, raws, &n_raw, err, sizeof err) == 0);
    CHECK(cfg_clone_sk_sets_profile_type(raws, n_raw));
  }
  for (i = 0; i < N(command); i++) {
    CHECK(sk_sid2_pair(command[i], &type[0]) == 0);
    CHECK(cfg_clone_sk_split(type, 1, raw, 1, 1, types, &n_type, raws, &n_raw, err, sizeof err) == 0);
    CHECK(n_raw == 1 && !cfg_clone_sk_sets_profile_type(raws, n_raw));
  }
  CHECK(!cfg_clone_sk_sets_profile_type(raws, 0));
  CHECK(strstr(CLONE_SK_PROFILE_TYPE_TEXT, "keeps its SID type") != NULL);
  CHECK(strstr(CLONE_SK_PROFILE_TYPE_TEXT, "--clone-sync on a dual SID socket") != NULL);
}

static void test_sk_version_key(void)
{
  static const uint8_t cfg[64] = { 1, 12, 1, 14 };
  const CloneKey *k = key_of(CHIP_SKPICO, "fw-version");
  const CloneKey *k1 = key_of(CHIP_SKPICO, "sid1-type");
  uint8_t ver[32];
  CloneRaw raw;
  CloneBusResult res;
  CloneChipPlan a, b;
  CloneSetPair pair;
  Mock m;
  char text[96], err[CLONE_CHIPS_ERR_LEN];
  int32_t v = -1;
  CHECK(k->flags & CLONE_KEYF_RO);
  CHECK(cfg_clone_parse_pair(CHIP_SKPICO, "fw-version=SKpico0.30/DAC64", &pair, err, sizeof err) != 0);
  CHECK(strstr(err, "read only") != NULL);
  /* The key adds no chip access */
  CHECK(cfg_clone_build_read(CHIP_SKPICO, &k, 1, &a, err, sizeof err) == 0);
  CHECK(cfg_clone_build_read(CHIP_SKPICO, &k1, 1, &b, err, sizeof err) == 0);
  CHECK(steps_eq(a.enter, a.n_enter, b.enter, b.n_enter) && steps_eq(a.body, a.n_body, b.body, b.n_body));
  CHECK(steps_eq(a.exit, a.n_exit, b.exit, b.n_exit) && a.n_reads == b.n_reads && a.n_tags == b.n_tags);
  /* Regular line */
  sk_version(ver, 0);
  memcpy(ver + 6, "0.30/DAC64", 10);
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0 && raw.u64fw == 0);
  CHECK(cfg_clone_key_decode(k, &raw, &v) == 0);
  cfg_clone_key_format_raw(k, &raw, text, sizeof text);
  CHECK_STR(text, "SKpico0.30/DAC64");
  /* U64 line */
  sk_version(ver, 1);
  memcpy(ver + 6, "0.30/UDAC64", 11);
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0 && raw.u64fw == 1);
  cfg_clone_key_format_raw(k, &raw, text, sizeof text);
  CHECK_STR(text, "SKpico0.30/UDAC64");
  /* Bytes outside 2..5 are not decoded, a space or a control byte ends the text */
  ver[10] = ' ';
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0);
  CHECK(cfg_clone_sk_version_text(&raw, text, sizeof text) == 0);
  CHECK_STR(text, "SKpico0.30");
  ver[10] = '/'; ver[6] = 0x10;
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0);
  cfg_clone_key_format_raw(k, &raw, text, sizeof text);
  CHECK_STR(text, "SKpico");
  /* All 32 bytes printable: text stops at the end of its string area */
  sk_version(ver, 0);
  memset(ver + 6, 'x', sizeof ver - 6);
  CHECK(sk_read_image(ver, cfg, &raw, &res, &m) == 0);
  CHECK(cfg_clone_sk_version_text(&raw, text, sizeof text) == 0 && strlen(text) == 32);
  /* No version in the image */
  memset(&raw, 0, sizeof raw);
  CHECK(cfg_clone_sk_version_text(&raw, text, sizeof text) != 0);
  CHECK_STR(text, "unknown");
  CHECK(cfg_clone_key_decode(k, &raw, &v) != 0);
  cfg_clone_key_format_value(k, 0, text, sizeof text);
  CHECK_STR(text, "unknown");
}

/* TESID */

static void test_te_keys(void)
{
  static const CloneStep want_all[] = {
    CLONE_W(0x1C, 0xE1, 30), CLONE_W(0x1F, 'T', 30), CLONE_W(0x1E, 'Q', 30), CLONE_W(0x1D, 0xC9, 30),
  };
  static const CloneStep w_filter[] = { CLONE_W(0x1C, 0xE0, 30) };
  static const CloneStep w_bad_filter[] = { CLONE_W(0x1C, 0xE2, 30) };
  static const CloneStep w_waves[] = { CLONE_W(0x1F, 'T', 30), CLONE_W(0x1E, 'Q', 30), CLONE_W(0x1D, 0xCF, 30) };
  static const CloneStep w_short[] = { CLONE_W(0x1F, 'T', 30), CLONE_W(0x1E, 'Q', 30) };
  static const CloneStep w_order[] = { CLONE_W(0x1E, 'Q', 30), CLONE_W(0x1F, 'T', 30), CLONE_W(0x1D, 0xC0, 30) };
  static const CloneStep w_model[] = { CLONE_W(0x1F, 'D', 6) };
  static const CloneStep r_1d[] = { CLONE_R(0x1D, 6) };
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  CloneSetPair pairs[4];
  CloneChipPlan cp;
  CloneBusPlan p;
  char err[CLONE_CHIPS_ERR_LEN];
  uint8_t chip = 0;
  CHECK(cfg_clone_chip_keys(CHIP_TESID, keys, CLONE_CHIPS_MAX_KEYS) == 6);
  CHECK(cfg_clone_chip_supported(CHIP_TESID) && cfg_clone_chip_max_sid(CHIP_TESID) == 1);
  CHECK(cfg_clone_chip_from_name("tesid", &chip) == 0 && chip == CHIP_TESID);
  CHECK(key_of(CHIP_TESID, "type")->flags & CLONE_KEYF_TYPE);
  CHECK(key_of(CHIP_TESID, "filter")->flags & CLONE_KEYF_WRITEONLY);
  /* filter, alt-triangle and alt-noise: one $1c write and one waveform write with bits 1 and 8 */
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "filter=cb", &pairs[0], err, sizeof err) == 0 && pairs[0].value == 1);
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "alt-triangle=on", &pairs[1], err, sizeof err) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "alt-noise=on", &pairs[2], err, sizeof err) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "alt-saw=off", &pairs[3], err, sizeof err) == 0);
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "filter=srr", &pairs[0], err, sizeof err) != 0);
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "filter=cb", &pairs[0], err, sizeof err) == 0);
  CHECK(cfg_clone_te_build_write(pairs, 4, &cp, err, sizeof err) == 0);
  CHECK(cp.chip == CHIP_TESID && cp.n_enter == 0 && cp.n_exit == 0 && cp.n_reads == 0);
  CHECK(steps_eq(cp.body, cp.n_body, want_all, N(want_all)));
  CHECK(check_chip_plan(CHIP_TESID, &cp, err, sizeof err) == 0);
  /* filter alone: no waveform write */
  CHECK(cfg_clone_te_build_write(pairs, 1, &cp, err, sizeof err) == 0 && cp.n_body == 1);
  /* type goes through CLONE_SET_SIDTYPE, never a bus write */
  CHECK(cfg_clone_parse_pair(CHIP_TESID, "type=6581", &pairs[0], err, sizeof err) == 0);
  CHECK(cfg_clone_te_build_write(pairs, 1, &cp, err, sizeof err) != 0);
  /* Whitelist */
  p = make_plan(NULL, 0, w_filter, N(w_filter), NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) == 0);
  p = make_plan(NULL, 0, w_waves, N(w_waves), NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) == 0);
  p = make_plan(NULL, 0, w_bad_filter, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) != 0);
  p = make_plan(NULL, 0, w_short, N(w_short), NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) != 0);
  p = make_plan(NULL, 0, w_order, N(w_order), NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) != 0);
  p = make_plan(NULL, 0, w_model, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) != 0);
  p = make_plan(NULL, 0, r_1d, 1, NULL, 0); CHECK(cfg_clone_check_plan(CHIP_TESID, &p, err, sizeof err) != 0);
}

/* FMOpl command */

static void test_fmopl_ids(void)
{
  enum { X = CFG_FMOPL_NO_ID };
  /* en1 ds1 en2 ds2 flipped mixed, ids */
  static const struct { int f[6]; uint8_t id[CFG_FMOPL_SLOTS]; } v[] = {
    { { 0, 0, 0, 0, 0, 0 }, { X, X, X, X } },
    { { 0, 0, 1, 0, 0, 0 }, { X, X, 0, X } },
    { { 0, 0, 1, 1, 0, 0 }, { X, X, 0, 1 } },
    { { 0, 1, 1, 1, 0, 0 }, { X, X, 0, 1 } },
    { { 1, 0, 0, 0, 0, 0 }, { 0, X, X, X } },
    { { 1, 0, 0, 1, 0, 0 }, { 0, X, X, X } },
    { { 1, 0, 1, 0, 0, 0 }, { 0, X, 1, X } },
    { { 1, 0, 1, 1, 0, 0 }, { 0, X, 1, 2 } },
    { { 1, 1, 0, 0, 0, 0 }, { 0, 1, X, X } },
    { { 1, 1, 1, 0, 0, 0 }, { 0, 1, 2, X } },
    { { 1, 1, 1, 1, 0, 0 }, { 0, 1, 2, 3 } },
    { { 1, 0, 1, 0, 1, 0 }, { 1, X, 0, X } },
    { { 1, 0, 1, 0, 0, 1 }, { 0, X, 1, X } },  /* mixed needs quad */
    { { 1, 1, 0, 0, 1, 1 }, { 0, 1, X, X } },  /* flags without effect */
    { { 1, 0, 1, 1, 1, 0 }, { 2, X, 0, 1 } },
    { { 1, 1, 1, 0, 1, 0 }, { 1, 2, 0, X } },
    { { 1, 1, 1, 1, 1, 0 }, { 2, 3, 0, 1 } },
    { { 1, 1, 1, 1, 0, 1 }, { 0, 3, 1, 2 } },
    { { 1, 1, 1, 1, 1, 1 }, { 1, 3, 0, 2 } },
  };
  for (size_t i = 0; i < N(v); i++) {
    uint8_t id[CFG_FMOPL_SLOTS];
    cfg_fmopl_ids(v[i].f[0], v[i].f[1], v[i].f[2], v[i].f[3], v[i].f[4], v[i].f[5], id);
    CHECK(bytes_eq(id, sizeof id, v[i].id, sizeof v[i].id));
  }
}

/* Slots of a quad setup on clone chips without FMOpl */
static CfgFmoplSlots fmopl_quad(void)
{
  const CfgFmoplSlots s = { { 0, 1, 2, 3 }, { 3, 3, 2, 2 }, { CHIP_ARM2SID, CHIP_ARM2SID } };
  return s;
}

static void test_fmopl_pick(void)
{
  CfgFmoplSlots s;
  CfgFmoplPick p;
  int i;

  s = fmopl_quad();
  p = cfg_fmopl_pick(&s);
  CHECK(p.sidno == 0 && p.refused == 0 && p.unaddressed == 0 && p.cleared == 0);
  /* Each slot alone gives its id + 1 */
  for (i = 0; i < CFG_FMOPL_SLOTS; i++) {
    s = fmopl_quad();
    s.type[i] = CFG_FMOPL_TYPE;
    p = cfg_fmopl_pick(&s);
    CHECK(p.sidno == i + 1 && p.cleared == 0);
  }
  /* Number follows the id, not a slot */
  s = fmopl_quad();
  cfg_fmopl_ids(1, 0, 1, 0, 1, 0, s.id);
  s.type[2] = CFG_FMOPL_TYPE;
  CHECK(cfg_fmopl_pick(&s).sidno == 1);
  /* The first usable slot wins, others get cleared */
  s = fmopl_quad();
  s.type[1] = s.type[3] = CFG_FMOPL_TYPE;
  p = cfg_fmopl_pick(&s);
  CHECK(p.sidno == 2 && p.cleared == 0x8);
  /* No address */
  s = fmopl_quad();
  cfg_fmopl_ids(1, 0, 1, 0, 0, 0, s.id);
  s.type[1] = CFG_FMOPL_TYPE;
  p = cfg_fmopl_pick(&s);
  CHECK(p.sidno == 0 && p.unaddressed == 0x2 && p.cleared == 0);
  s.type[2] = CFG_FMOPL_TYPE;
  p = cfg_fmopl_pick(&s);
  CHECK(p.sidno == 2 && p.unaddressed == 0x2 && p.cleared == 0x2);
  /* SIDKick-pico refuses SID 1 of either socket and takes SID 2 */
  for (i = 0; i < CFG_FMOPL_SLOTS; i++) {
    s = fmopl_quad();
    s.chiptype[0] = s.chiptype[1] = CHIP_SKPICO;
    s.type[i] = CFG_FMOPL_TYPE;
    p = cfg_fmopl_pick(&s);
    if (i % 2 == 0) CHECK(p.sidno == 0 && p.refused == (1 << i) && p.cleared == 0);
    else CHECK(p.sidno == i + 1 && p.refused == 0);
  }
  /* A refusal follows the chip type of its own socket */
  s = fmopl_quad();
  s.chiptype[0] = CHIP_SKPICO;
  s.type[0] = s.type[2] = CFG_FMOPL_TYPE;
  p = cfg_fmopl_pick(&s);
  CHECK(p.sidno == 3 && p.refused == 0x1 && p.cleared == 0x1);
}

static void test_fmopl_command(void)
{
  CfgFmoplSlots s = fmopl_quad();
  CfgFmoplPick p = cfg_fmopl_pick(&s);
  uint8_t en = 9, sidno = 9;

  /* Enable without a usable SID sends nothing */
  CHECK(!cfg_fmopl_command(true, &p, &en, &sidno));
  CHECK(en == 9 && sidno == 9);
  /* Disable clears, with and without a SID typed FMOpl */
  CHECK(cfg_fmopl_command(false, &p, &en, &sidno));
  CHECK(en == 0 && sidno == 0);
  s.type[3] = CFG_FMOPL_TYPE;
  p = cfg_fmopl_pick(&s);
  en = sidno = 9;
  CHECK(cfg_fmopl_command(false, &p, &en, &sidno));
  CHECK(en == 0 && sidno == 0);
  /* Enable carries the SID number */
  CHECK(cfg_fmopl_command(true, &p, &en, &sidno));
  CHECK(en == 1 && sidno == 4);
}

int main(void)
{
  test_encoders();
  test_packing_limit();
  test_boundaries();
  test_expect_failure_runs_exit();
  test_body_failure_and_exit_failure();
  test_exit_failure_alone();
  test_read_timeout();
  test_read_error_codes();
  test_exit_runs_after_failed_enter_write();
  test_cancel();
  test_too_many_reads();
  test_setup_refusals();
  test_dry_run();
  test_gate();
  test_key_table();
  test_parse_pairs();
  test_value_roundtrip();
  test_decode_vectors();
  test_type_routes();
  test_pd_plans();
  test_arm_plans();
  test_arm_mem_keys();
  test_arm_right_channel();
  test_arm_sfx_text();
  test_arm_cs2_text();
  test_arm_map_note();
  test_custom_core();
  test_arm_mem_whitelist();
  test_sidemu_plans();
  test_whitelist();
  test_exit_on_every_plan();
  test_chip_dry_run();
  test_sk_keys();
  test_sk_plans();
  test_sk_whitelist();
  test_fs_keys();
  test_fs_plans();
  test_fs_whitelist();
  test_bs_plans();
  test_bs_whitelist();
  test_new_chip_dry_run();
  test_te_keys();
  test_sk_u64_sid2();
  test_sk_warnings();
  test_sk_profile_type();
  test_sk_version_key();
  test_fmopl_ids();
  test_fmopl_pick();
  test_fmopl_command();
  printf("cfg_clone_test: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
