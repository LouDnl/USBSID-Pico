/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_chips.h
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
 * Per chip session plans of PDsid, ARMSID, ARM2SID, SIDEmu, SKPico, FPGASID
 * and BackSID as data for
 * the plan executor of cfg_clone_bus.h: key lookup, KEY=VALUE parsing, read
 * and write plans, decoding, register whitelist and type routing.
 * This file makes no driver call and touches no board, the unit tests link it.
 */

#ifndef _CFG_CLONE_CHIPS_H_
#define _CFG_CLONE_CHIPS_H_
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "usbsid_protocol.h"
#include "cfg_clone_bus.h"
#include "cfg_clone_keys.h"

#ifdef __cplusplus
  extern "C" {
#endif

/* Limits */
#define CLONE_CHIPS_MAX_KEYS   48    /* Keys in one get or set */
#define CLONE_CHIPS_MAX_ENTER  128   /* Steps of the enter block */
#define CLONE_CHIPS_MAX_BODY   160   /* Steps of the body block */
#define CLONE_CHIPS_MAX_EXIT   8     /* Steps of the exit block */
#define CLONE_CHIPS_MAX_TAGS   128   /* Tagged reads of a plan */
#define CLONE_CHIPS_ERR_LEN    256   /* Error text size */
#define CLONE_RAW_SIZE         256   /* Raw register image size */

/* Result of cfg_clone_key_find() for a name that is not offered */
#define CLONE_KEY_UNKNOWN     (-1)  /* Not a key of this chip */
#define CLONE_KEY_LATER       (-2)  /* A key of a later version of the key set */

/* Firmware line a value name belongs to */
typedef enum CloneNameLine {
  CLONE_NAMES_ANY = 0,  /* A number or a name of both SKPico lines, or any other chip */
  CLONE_NAMES_REGULAR,  /* A name of the regular SKPico line only */
  CLONE_NAMES_U64,      /* A name of the SKPico U64 line only */
} CloneNameLine;

/* A key with its new value */
typedef struct CloneSetPair {
  const CloneKey *key;
  int32_t value;  /* Index, number or flag value of the key */
  uint8_t line;   /* CloneNameLine of the value text */
} CloneSetPair;

/* Raw register image read from a chip, indexed by read tag */
typedef struct CloneRaw {
  uint8_t val[CLONE_RAW_SIZE];
  uint8_t have[CLONE_RAW_SIZE];
  uint8_t u64fw;  /* SKPico: version string marks the U64 firmware line */
} CloneRaw;

/* Raw image tags of the chips that read more than one register block */
#define CLONE_TAG_SK_VER    0x80  /* SKPico version string byte j at 0x80 + j, profile byte i at i */
#define CLONE_TAG_FS_SID(s) (0x20 * (s))  /* FPGASID config registers of SID s: + register, diag registers at their number */
#define CLONE_TAG_BS_TRY    0xA0  /* BackSID filter read, try i at 0xA0 + i, version and hardware at their index */

/* A read of a plan: its position in executor result reads */
typedef struct CloneTag {
  uint8_t tag;    /* Index in CloneRaw */
  uint8_t phase;  /* 0 current values, 1 verify values */
  uint8_t count;  /* Reads of this tag, 2 for the PDsid type */
  uint16_t idx;   /* Index of the first read in CloneBusResult.reads */
} CloneTag;

/* One session as steps, built by the cfg_clone_build_* functions */
typedef struct CloneChipPlan {
  uint8_t chip;
  CloneStep enter[CLONE_CHIPS_MAX_ENTER];
  size_t n_enter;
  CloneStep body[CLONE_CHIPS_MAX_BODY];
  size_t n_body;
  CloneStep exit[CLONE_CHIPS_MAX_EXIT];
  size_t n_exit;
  CloneTag tags[CLONE_CHIPS_MAX_TAGS];
  size_t n_tags;
  size_t n_reads;  /* Reads of enter and body together */
} CloneChipPlan;

/* Verify outcome of one set pair */
typedef enum CloneVerify {
  CLONE_VERIFY_OK = 0,
  CLONE_VERIFY_MISMATCH,    /* The chip reads another value */
  CLONE_VERIFY_UNVERIFIED,  /* The key has no readback */
} CloneVerify;

/* SKPico warnings, bits of cfg_clone_sk_warnings() */
#define CLONE_SK_WARN_PST        0x01  /* Pseudo stereo selected on the U64 line */
#define CLONE_SK_WARN_SID2_NONE  0x02  /* Board dual SID on, chip SID 2 type none */

/* Refusal text of FMOpl on the SKPico U64 line */
#define CLONE_SK_U64_FMOPL_TEXT  "FMOpl is not available on Ultimate64 firmware"

/* Warn about a SID 2 type set by profile write on the SKPico U64 line */
#define CLONE_SK_PROFILE_TYPE_TEXT \
  "sid2-type changes the chip profile only: the board config keeps its SID type, " \
  "--clone-sync on a dual SID socket writes the board type over this setting"

/* Chips and keys */

/** Return the CLI name of a chip (pdsid, armsid, arm2sid, skpico, sidemu, fpgasid, backsid, tesid) or NULL */
const char * cfg_clone_chip_cli_name(uint8_t chip);
/** Parse a CLI chip name (any case), 0 or -1 */
int cfg_clone_chip_from_name(const char *name, uint8_t *chip);
/** Return 1 for a chip whose keys are implemented (every clone chip with a bus config except RedipSID) */
int cfg_clone_chip_supported(uint8_t chip);
/** Return the number of SIDs a chip answers for: 1,
 *  2 for ARM2SID, SKPico and FPGASID, 0 for an unsupported chip */
int cfg_clone_chip_max_sid(uint8_t chip);
/** Return table row count and the table */
const CloneKey * cfg_clone_key_table_get(size_t *count);
/** Collect keys of a chip in table order, returns the count */
size_t cfg_clone_chip_keys(uint8_t chip, const CloneKey **out, size_t max);
/** Collect the keys of a chip that exist on a SKPico firmware line (u64fw 1) or on every line of another chip */
size_t cfg_clone_chip_keys_line(uint8_t chip, int u64fw, const CloneKey **out, size_t max);
/** Return 0 when a set of this key is allowed on an SKPico line,
 *  else -1 with the reason in err */
int cfg_clone_key_line_check(const CloneKey *key, int u64fw, char *err, size_t cap);
/** Return the SID number (1 or 2) a type key changes, 0 for a key that is not a type key */
int cfg_clone_key_type_sid(const CloneKey *key);
/**
 * @brief: Check a set pair against the SKPico firmware line: its key and, for
 * sid2-type, its value and name line.
 *
 * @return: 0 or -1 with the reason in err
 */
int cfg_clone_pair_line_check(const CloneSetPair *pair, int u64fw, char *err, size_t cap);
/** Return 1 when a pair is valid on the SKPico U64 line only, a dry run assumes that line then */
int cfg_clone_pair_needs_u64(const CloneSetPair *pair);
/**
 * @brief: Check every SKPico pair against the line and sort it into type steps
 * and profile writes. U64 sid2-type none and pseudo stereo are profile writes.
 *
 * types_out and raws_out hold CLONE_CHIPS_MAX_KEYS pairs each.
 *
 * @return: 0 or -1 with the reason in err
 */
int cfg_clone_sk_split(const CloneSetPair *types, size_t n_type, const CloneSetPair *raws, size_t n_raw, int u64fw,
                       CloneSetPair *types_out, size_t *n_type_out, CloneSetPair *raws_out, size_t *n_raw_out,
                       char *err, size_t cap);
/** Return 1 when the profile write pairs of cfg_clone_sk_split() set a SID type */
int cfg_clone_sk_sets_profile_type(const CloneSetPair *raws, size_t count);
/**
 * @brief: Return the CLONE_SK_WARN_* bits of a SKPico profile image.
 *
 * @param dualsid: 1 when the board socket is in dual SID mode, 0 without a board
 */
unsigned cfg_clone_sk_warnings(const CloneRaw *raw, int dualsid);
/** Return the text of one CLONE_SK_WARN_* bit, never NULL */
const char * cfg_clone_sk_warning_text(unsigned bit);
/**
 * @brief: Copy SKPico version string of a decoded image, it ends at the
 * first byte that is not printable or is a space.
 *
 * @return: 0, or -1 with "unknown" in buf when the image holds no version string
 */
int cfg_clone_sk_version_text(const CloneRaw *raw, char *buf, size_t cap);
/** Return 0 when the value may be set, -1 for a display only value (none, mixed, fm-passive) */
int cfg_clone_value_settable(const CloneKey *key, int32_t value, char *err, size_t cap);
/** Look up a key of a chip, 0, CLONE_KEY_UNKNOWN or CLONE_KEY_LATER */
int cfg_clone_key_find(uint8_t chip, const char *name, const CloneKey **key);
/** Format accepted values of a key as text,
 *  returns the length that would be written */
int cfg_clone_key_values_text(const CloneKey *key, char *buf, size_t cap);
/** Format table of one chip, 0 = every supported chip,
 *  returns the length that would be written */
int cfg_clone_format_keys(char *buf, size_t cap, uint8_t chip);

/* Values */

/**
 * @brief: Parse the text of a value for a key.
 *
 * Names come first, then a bare number as index (ENUM, FLAG) or value (INT).
 *
 * @param err: Receives problem as text, may be NULL
 * @return: 0 or -1
 */
int cfg_clone_key_parse_value(const CloneKey *key, const char *text, int32_t *out, char *err, size_t cap);
/**
 * @brief: Parse KEY=VALUE for a chip. A read only key, an unknown key and a
 * key of a later key set are refused.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_parse_pair(uint8_t chip, const char *arg, CloneSetPair *pair, char *err, size_t cap);
/** Refuse a duplicate key or more than CLONE_CHIPS_MAX_KEYS pairs, 0 or -1 */
int cfg_clone_check_pairs(const CloneSetPair *pairs, size_t count, char *err, size_t cap);
/** Format a value as text: name, number, $xx, major.minor or "unknown" for a negative value (negative numbers of keys with a negative range are numbers) */
int cfg_clone_key_format_value(const CloneKey *key, int32_t value, char *buf, size_t cap);
/** As cfg_clone_key_format_value,
 *  with names of the SKPico U64 line when u64fw is 1 */
int cfg_clone_key_format_value_ex(const CloneKey *key, int32_t value, int u64fw, char *buf, size_t cap);
/** Decode a key value from a raw image, 0 (value is -1 when chip state is
 *  not understood or a key has no readback) or -1 when its register was not read */
int cfg_clone_key_decode(const CloneKey *key, const CloneRaw *raw, int32_t *value);
/**
 * @brief: Format the value a key has in a raw image, "unknown" when it cannot
 * be decoded. An ARM2SID map slot shows the vendor configurator view when
 * emulation mode and pin connection were read. Another value that was
 * read and is not understood is "unknown($xx)" with the raw value.
 *
 * @return: Length that would be written
 */
int cfg_clone_key_format_raw(const CloneKey *key, const CloneRaw *raw, char *buf, size_t cap);

/* ARM2SID channels */

/** Return 1 for a failed identity check of ARM2SID SID 2, the left channel tells why */
int cfg_clone_arm_right_failed(uint8_t chip, int sid, const CloneBusResult *res);
/** Return the ARM2SID emulation value: 0 sid, 1 sfx, 2 sfx+sid, -1 unknown */
int cfg_clone_arm_emulation(const CloneRaw *raw);
/**
 * @brief: Write the failure text of a silent SID 2 in emulation mode sfx or
 * sfx+sid. On pin connection socket the text names a vendor view of SID/1
 * (map0) and SID/2 (map4).
 *
 * @param left: Image of SID 1 with emulation, connection, map0 and map4, or NULL
 * @return: 0, or -1 with an empty buf for another emulation value
 */
int cfg_clone_arm_right_text(const CloneRaw *left, char *buf, size_t cap);
/**
 * @brief: Write refusal text for an ARM2SID target without a config
 * endpoint: socket 2, or SID 2 of socket 1 when its map slot holds no SID
 * role, while the map places a SID or SFX role behind CS2 (map4 to map7).
 * Socket 1 SID 1 never refuses.
 *
 * @param map: Image of socket 1 SID 1 with emulation, connection and the map slots, or NULL
 * @param socket: Target socket 1 or 2
 * @param sid: Target SID 1 or 2
 * @return: Number of roles behind CS2 with text in buf,
 *   -1 with an empty buf when the target is reachable
 */
int cfg_clone_arm_cs2_text(const CloneRaw *map, int socket, int sid, char *buf, size_t cap);
/**
 * @brief: Write a note on keys of a list that the vendor configurator
 * shows differently: map slots storing another value than shown, keys it dims
 * in this emulation mode and filter items outside their range.
 *
 * @return: Number of keys named, 0 with an empty buf
 */
int cfg_clone_arm_map_note(const CloneKey * const *keys, size_t count, const CloneRaw *raw, char *buf, size_t cap);
/**
 * @brief: Append emulation and connection keys to a key list that names an
 * ARM2SID memory map key: the vendor view and cfg_clone_arm_map_note() need both.
 *
 * @return: New key count, at most max
 */
size_t cfg_clone_arm_note_keys(const CloneKey **keys, size_t count, size_t max);

/* ARM filter items, exposed for tests */

/** Return $1f byte of a filter item 0..3 for its key value */
uint8_t cfg_clone_arm_encode(int item, int value);
/** Decode filter item 0..3 from query bytes, -1 when outside the key range */
int cfg_clone_arm_decode(int item, uint8_t p, uint8_t q);
/** Return 1 when new differs from old only in allowed bits of a SIDEmu offset */
int cfg_clone_sidemu_byte_ok(uint8_t off, uint8_t old_val, uint8_t new_val);
/** Return 1 when a SIDEmu offset may be written by the host */
int cfg_clone_sidemu_write_off_ok(uint8_t off);

/* Plans */

/** Fill a CloneBusPlan view over a chip plan */
void cfg_clone_plan_view(const CloneChipPlan *plan, CloneBusPlan *out);
/**
 * @brief: Build a session that reads the given keys.
 *
 * ENTER holds chip enter and identity check, BODY holds reads, EXIT
 * leaves the config mode.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_build_read(uint8_t chip, const CloneKey * const *keys, size_t count,
                         CloneChipPlan *plan, char *err, size_t cap);
/**
 * @brief: Build the FPGASID probe session: diag mode, identifier check
 * ($F51D), FPGA revision and diag registers of given keys.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_fs_build_probe(const CloneKey * const *keys, size_t count, CloneChipPlan *plan, char *err, size_t cap);
/**
 * @brief: Build the FPGASID session that reads config registers of SID 1
 * or 2 for keys that use them. SID 2 uses the swap cookie.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_fs_build_read(int sid, const CloneKey * const *keys, size_t count, CloneChipPlan *plan, char *err, size_t cap);
/**
 * @brief: Build the FPGASID session that writes keys of SID 1 or 2.
 *
 * The old $1e and $1f bytes come from a read session and are guarded with
 * EXPECT. Writes go in the order $1e, $1f, $1c, $1d, verify reads follow.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_fs_build_write(int sid, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                             CloneChipPlan *plan, char *err, size_t cap);
/**
 * @brief: Build the TESID session that writes filter and alt- keys.
 *
 * Write only, no reads. The alt- keys share one write: given ones set
 * their bit, the others are sent as off.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_te_build_write(const CloneSetPair *pairs, size_t count, CloneChipPlan *plan, char *err, size_t cap);
/**
 * @brief: Refuse FPGASID keys that need the SID 2 swap mode on a chip below FPGA revision 7.
 *
 * Covers sid2- keys, a type key of SID 2 and a leds value that sets the SID 2 bit.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_fs_check_rev(const CloneSetPair *types, size_t n_type, const CloneSetPair *raws, size_t n_raw,
                           int rev, char *err, size_t cap);
/** Return the SIDs whose config registers a key uses: bit 0 SID 1, bit 1 SID 2, 0 for a diag key */
int cfg_clone_fs_key_sids(const CloneKey *key);
/** Build a session that reads custom flags of SIDEmu custom model 1..3 */
int cfg_clone_build_custom_flags(int custom, CloneChipPlan *plan, char *err, size_t cap);
/** Return SIDEmu flags offset of custom model 1..3, 0 for another number */
uint8_t cfg_clone_custom_flags_off(int custom);
/**
 * @brief: Build the session that writes raw keys.
 *
 * The session reads current bytes and guards them with EXPECT, writes
 * merged bytes and reads them back. The old image comes from a read
 * session of those keys. Type keys are not accepted.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_build_write(uint8_t chip, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                          CloneChipPlan *plan, char *err, size_t cap);
/**
 * @brief: Fill a raw image from the reads of a plan.
 *
 * @param phase: 0 for current values, 1 for the verify values of a write plan
 * @return: 0 or -1 (missing read, unstable PDsid type read)
 */
int cfg_clone_plan_raw(const CloneChipPlan *plan, int phase, const uint8_t *reads, size_t n_reads,
                       CloneRaw *raw, char *err, size_t cap);
/** As cfg_clone_plan_raw, but keeps what raw already holds (merge the sessions of one command) */
int cfg_clone_plan_raw_add(const CloneChipPlan *plan, int phase, const uint8_t *reads, size_t n_reads,
                           CloneRaw *raw, char *err, size_t cap);
/** Compare an image read after a write with pairs,
 *  result per pair, actual receives value read */
int cfg_clone_verify_raw(const CloneRaw *raw, const CloneSetPair *pairs, size_t count,
                         int *result, int32_t *actual, char *err, size_t cap);
/** Decode BackSID filter of an image like the firmware:
 *  two equal replies in a row, 0..2 or -1 */
int cfg_clone_bs_filter(const CloneRaw *raw);
/** Compare verify reads of a write plan with pairs,
 *  result per pair, actual receives read value */
int cfg_clone_verify_write(const CloneChipPlan *plan, const CloneSetPair *pairs, size_t count,
                           const uint8_t *reads, size_t n_reads, int *result, int32_t *actual,
                           char *err, size_t cap);
/**
 * @brief: Check a plan against the register whitelist of its chip.
 *
 * Refuses a write outside the whitelist, a type write, flash saves, SIDEmu
 * command offset and a plan without an exit block of its chip.
 *
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_check_plan(uint8_t chip, const CloneBusPlan *plan, char *err, size_t cap);
/** Fill an image with the values a dry run assumes: every register $00, custom flags $01, SKPico regular line defaults, FPGASID revision 7 */
void cfg_clone_assumed_raw(uint8_t chip, CloneRaw *raw);
/** As cfg_clone_assumed_raw,
 *  u64fw 1 gives SKPico defaults of the U64 firmware line */
void cfg_clone_assumed_raw_line(uint8_t chip, int u64fw, CloneRaw *raw);

/* Type routing */

/**
 * @brief: Map a type key value to the CLONE_SET_SIDTYPE type and variant.
 *
 * @param custom_flags: Flags byte of the SIDEmu custom model, -1 when not read
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_route_type(const CloneKey *key, int32_t value, int custom_flags,
                         uint8_t *type, uint8_t *variant, char *err, size_t cap);
/** Return 1 for a SIDEmu model value that is a custom model, number 1..3 in custom */
int cfg_clone_model_is_custom(int32_t value, int *custom);
/**
 * @brief: Check a SIDEmu custom model against a requested SID type.
 *
 * Pass every enabled model for a type other than 6581 or 8580.
 *
 * @param custom: Custom model 1..3
 * @param flags: Flags byte of the model, -1 when not read
 * @param type: SID type, 2 = 8580, 3 = 6581
 * @param source: Text naming the origin of type, used in a refusal
 * @param core: Receives core type of an enabled model, 0 otherwise, may be NULL
 * @return: 0 or -1 with the problem in err
 */
int cfg_clone_check_custom_core(int custom, int flags, uint8_t type, const char *source, uint8_t *core,
                                char *err, size_t cap);

#ifdef __cplusplus
  }
#endif

#endif /* _CFG_CLONE_CHIPS_H_ */
