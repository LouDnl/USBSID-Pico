/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_bus.h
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
 * Host-side bus layer for clone chip register sequences: step and plan
 * types, a plan executor, frame encoders, a dry-run recorder, a safety
 * gate and USB adapter declarations. The executor talks to a bus only
 * through a CloneBusOps table; a mock, a recorder and a USB adapter plug
 * in alike. This header does not include cfg_usbsid.h (which defines
 * globals) or the driver header: its USB adapter takes a driver handle as
 * a plain pointer.
 */

#ifndef _CFG_CLONE_BUS_H_
#define _CFG_CLONE_BUS_H_
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "usbsid_protocol.h"

#ifdef __cplusplus
  extern "C" {
#endif

/* Limits and constants */

#define CLONE_BUS_MAX_BATCH     15    /* Cycled write items per packet */
#define CLONE_BUS_MS_MARGIN     5     /* Added to every MS step */
#define CLONE_BUS_MAX_READS     256   /* Reads kept in a result */
#define CLONE_BUS_ERR_LEN       128   /* Error text size, NUL included */
#define CLONE_BUS_MAX_FRAME     64    /* Largest frame the encoders write */
#define CLONE_BUS_PLAIN_CYCLES  6     /* Cycles the firmware adds to a plain write */

/* Return values of CloneBusOps read */
#define CLONE_BUS_READ_TIMEOUT  (-1)  /* No reply within the time limit */
#define CLONE_BUS_READ_ERROR    (-2)  /* Transport or state failure */
#define CLONE_BUS_READ_NODATA   (-3)  /* Dry run, no value exists */

/* Steps, offsets relative to the chip base */

typedef enum CloneStepType {
  CLONE_STEP_W = 0,  /* Write val to off, n bus cycles waited before it */
  CLONE_STEP_R,      /* Read off, n bus cycles waited before it */
  CLONE_STEP_CYC,    /* Delay n bus cycles */
  CLONE_STEP_MS,     /* Host sleep n ms, executor adds the margin */
  CLONE_STEP_EXPECT, /* The preceding read must return val */
} CloneStepType;

typedef struct CloneStep {
  uint8_t type;  /* CloneStepType */
  uint8_t off;   /* Register offset 0..0x1F, W and R */
  uint8_t val;   /* Write value or expected value */
  uint32_t n;    /* Cycles (W, R, CYC, 0..65535) or milliseconds (MS) */
} CloneStep;

#define CLONE_W(off, val, cyc)  { CLONE_STEP_W, (off), (val), (cyc) }
#define CLONE_R(off, cyc)       { CLONE_STEP_R, (off), 0, (cyc) }
#define CLONE_CYC(cyc)          { CLONE_STEP_CYC, 0, 0, (cyc) }
#define CLONE_MS(ms)            { CLONE_STEP_MS, 0, 0, (ms) }
#define CLONE_EXPECT(val)       { CLONE_STEP_EXPECT, 0, (val), 0 }

/* Plan with three blocks, EXIT runs after every ENTER or BODY outcome */
typedef struct CloneBusPlan {
  const CloneStep *enter;
  size_t n_enter;
  const CloneStep *body;
  size_t n_body;
  const CloneStep *exit;
  size_t n_exit;
} CloneBusPlan;

/* Bus ops table */

/* One write of a merged packet, addr is the absolute bus register */
typedef struct CloneBusItem {
  uint8_t addr;
  uint8_t val;
  uint16_t cycles;  /* Cycles waited before the write */
} CloneBusItem;

/**
 * Bus operations. A write_batch call holds 1..CLONE_BUS_MAX_BATCH items.
 * Ops return 0 on success and a negative value on failure, read returns
 * 0..255 or a CLONE_BUS_READ_* code. note is optional and may be NULL.
 */
typedef struct CloneBusOps {
  int (*write_batch)(void *ctx, const CloneBusItem *items, size_t count);
  int (*read)(void *ctx, uint8_t addr, uint16_t cycles);
  int (*delay_cycles)(void *ctx, uint16_t cycles);
  int (*sleep_ms)(void *ctx, uint32_t ms);
  int (*flush)(void *ctx);
  void (*note)(void *ctx, const char *text);  /* Stage and EXPECT markers */
} CloneBusOps;

/* Executor */

typedef enum CloneBusStage {
  CLONE_STAGE_NONE = 0,
  CLONE_STAGE_SETUP,  /* Bad plan, ops or options, nothing was sent */
  CLONE_STAGE_ENTER,
  CLONE_STAGE_BODY,
  CLONE_STAGE_EXIT,
} CloneBusStage;

typedef struct CloneBusOpts {
  uint8_t base;        /* Chip base: 0x00, 0x20, 0x40 or 0x60 */
  uint32_t ms_margin;  /* Added to every MS step */
  int dry_run;         /* Do not enforce EXPECT, a NODATA read passes it */
  const volatile int *cancel;  /* Optional, non-zero stops ENTER and BODY */
} CloneBusOpts;

typedef struct CloneBusResult {
  int ok;                          /* 1 when every block ran clean */
  int stage;                       /* CloneBusStage of the first error */
  int step;                        /* Index of the failed step in its block, -1 when none */
  char error[CLONE_BUS_ERR_LEN];   /* First error, empty when ok */
  char exit_error[CLONE_BUS_ERR_LEN];  /* First EXIT block error, empty when none */
  uint8_t reads[CLONE_BUS_MAX_READS];
  size_t n_reads;
} CloneBusResult;

/** Fill opts with base 0, the default margin, no dry run and no cancel flag */
void cfg_clone_bus_opts_default(CloneBusOpts *opts);

/**
 * @brief: Check a plan: offsets 0..0x1F, cycles 0..65535, known step types
 * and every EXPECT directly after a read of its block.
 *
 * @param err: Receives first problem as text, may be NULL
 * @return: 0 when valid, -1 when not
 */
int cfg_clone_validate_plan(const CloneBusPlan *plan, char *err, size_t cap);

/**
 * @brief: Run a plan on a bus.
 *
 * Merge consecutive writes per block into packets of at most 15 items.
 * Flush before every read and before every MS step, and once after EXIT.
 * Stop ENTER and BODY at the first failure, then always run EXIT. A failed
 * EXIT step is reported and remaining EXIT steps still run, it never
 * replaces the first error. A read that fails is an error ("read timeout").
 * A bad plan sends nothing and skips EXIT.
 *
 * @param ops: Bus operations
 * @param ctx: Passed to every op
 * @param plan: Plan to run
 * @param opts: Options, NULL for the defaults
 * @param res: Receives outcome, must not be NULL
 * @return: 1 when ok, else 0
 */
int cfg_clone_run_plan(const CloneBusOps *ops, void *ctx, const CloneBusPlan *plan,
                       const CloneBusOpts *opts, CloneBusResult *res);

/* Frame encoders, pure */

/**
 * @brief: Encode write items as one frame.
 *
 * One item with 6 cycles is a plain WRITE (00 REG VAL), one item with other
 * cycles is a CYCLED_WRITE (80 REG VAL HI LO), more items are one cycled
 * batch (80|4k, then REG VAL HI LO per item).
 *
 * @return: Frame length, 0 when count is 0 or above the batch limit or cap is too small
 */
size_t cfg_clone_encode_writes(const CloneBusItem *items, size_t count, uint8_t *out, size_t cap);
/** Encode a plain READ (40 REG 00), returns 3 */
size_t cfg_clone_encode_read(uint8_t addr, uint8_t *out);
/** Encode DELAY_CYCLES (C5 HI LO), returns 3 */
size_t cfg_clone_encode_delay(uint16_t cycles, uint8_t *out);

/* Dry-run recorder */

/**
 * Record ops as text into a caller buffer, one line per op. Offsets are the
 * bus register minus base. Lines: "# enter", "# body", "# exit", "PACKET k"
 * followed by indented "OFF:VAL cN" items, "READ OFF cN", "EXPECT VV",
 * "DELAY N", "FLUSH", "SLEEP N ms". Output that does not fit is cut and
 * truncated is set.
 */
typedef struct CloneRecorder {
  char *buf;
  size_t cap;
  size_t len;         /* Bytes written, NUL not counted */
  int truncated;
  uint8_t base;       /* Subtracted from addresses */
  int read_value;     /* Value returned by read, CLONE_BUS_READ_NODATA for none */
} CloneRecorder;

/** Prepare a recorder, buf receives NUL terminated text */
void cfg_clone_recorder_init(CloneRecorder *rec, char *buf, size_t cap, uint8_t base);
/** Return the recorder's ops table, pass a recorder as ctx */
const CloneBusOps * cfg_clone_recorder_ops(void);
/**
 * @brief: Record the plan as text without any bus access.
 *
 * Runs the executor with a recorder, EXPECT is not enforced.
 *
 * @return: Length of the text
 */
size_t cfg_clone_dry_run(const CloneBusPlan *plan, uint8_t base, char *buf, size_t cap);

/* Safety gate */

typedef enum CloneAckState {
  CLONE_ACK_UNKNOWN = 0,  /* Not checked */
  CLONE_ACK_OK,           /* READ_CONFIGACK replied 0 */
  CLONE_ACK_PENDING,      /* READ_CONFIGACK replied non-zero, the firmware drops raw ops */
  CLONE_ACK_NOREPLY,      /* READ_CONFIGACK got no reply */
} CloneAckState;

typedef enum CloneGateReason {
  CLONE_GATE_OK = 0,
  CLONE_GATE_BAD_KEY_CHIP,   /* Key chip is not a clone chip with a bus config */
  CLONE_GATE_CAPS_NOT_CLONE, /* CLONE_CAPS status NOT_CLONE */
  CLONE_GATE_CAPS_BUSY,      /* CLONE_CAPS status BUSY */
  CLONE_GATE_CAPS_STATUS,    /* Any other CLONE_CAPS status but OK */
  CLONE_GATE_REAL,           /* Real SID */
  CLONE_GATE_UNKNOWN,        /* Unidentified chip */
  CLONE_GATE_REDIPSID,       /* RedipSID has no bus config */
  CLONE_GATE_NO_SID_OK,      /* SID_OK flag missing */
  CLONE_GATE_CHIP_MISMATCH,  /* Caps chip differs from the key's chip */
  CLONE_GATE_ACK_PENDING,    /* Config is not acknowledged */
  CLONE_GATE_ACK_UNKNOWN,    /* READ_CONFIGACK not checked or no reply */
  CLONE_GATE_MIRRORED,       /* Socket two mirrors socket one */
  CLONE_GATE_SOCKET_DISABLED,
  CLONE_GATE_BAD_SID,        /* SID is not 1 or 2 */
  CLONE_GATE_NO_DUALSID,     /* SID 2 asked in a socket without dual SID */
  CLONE_GATE_NO_BUS,         /* Clone chip without a bus config */
  CLONE_GATE_COUNT,
} CloneGateReason;

/**
 * Gate input. A zeroed struct is refused: ack is unknown, its socket is not
 * enabled and caps status field must be filled from a reply.
 */
typedef struct CloneGateInput {
  uint8_t key_chip;       /* ChipType of the key or chip block */
  uint8_t caps_status;    /* CloneStatus of CLONE_CAPS */
  uint8_t caps_chip;      /* chip_type of CLONE_CAPS */
  uint8_t caps_flags;     /* CloneCapsFlags of CLONE_CAPS */
  int ack;                /* CloneAckState */
  uint8_t mirrored;       /* READ_SOCKETCFG byte 10 bit 0 */
  uint8_t socket_enabled; /* 1 when the socket is enabled */
  uint8_t sid;            /* SID of the socket, 1 or 2 */
  uint8_t dualsid;        /* 1 when the socket is in dual SID mode */
} CloneGateInput;

/** Check gate conditions in order, returns CLONE_GATE_OK or the first refusal */
CloneGateReason cfg_clone_gate(const CloneGateInput *in);
/** Return the text of a gate reason, never NULL */
const char * cfg_clone_gate_text(CloneGateReason reason);
/** Return 1 for a clone chip type that has a bus config */
int cfg_clone_chip_has_bus(uint8_t chip);

/* USB adapter (cfg_clone_bus_usb.c), never used by the tests */

/**
 * Adapter state. Every op fails without bus traffic until
 * cfg_clone_usb_begin() sets ack to CLONE_ACK_OK.
 */
typedef struct CloneUsbBus {
  void *us;   /* USBSIDitf of the opened board */
  int ack;    /* CloneAckState */
} CloneUsbBus;

/**
 * @brief: Check READ_CONFIGACK and arm the adapter.
 *
 * Sends the 6 byte config command and reads one reply byte. Call it before
 * every sequence.
 *
 * @param us: USBSIDitf of the opened board
 * @return: CloneAckState
 */
int cfg_clone_usb_begin(CloneUsbBus *bus, void *us);
/** Return the adapter ops table, pass a CloneUsbBus as ctx */
const CloneBusOps * cfg_clone_usb_ops(void);

#ifdef __cplusplus
  }
#endif

#endif /* _CFG_CLONE_BUS_H_ */
