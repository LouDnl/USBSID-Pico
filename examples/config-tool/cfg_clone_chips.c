/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_chips.c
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
#include <stdlib.h>
#include <string.h>
#include "cfg_clone_chips.h"
#include "cfg_clone_keys.h"

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* SIDType values of CLONE_SET_SIDTYPE */
#define TYPE_8580  2
#define TYPE_6581  3
#define TYPE_FMOPL 4

/* Raw image tags */
#define RAW_PD_FW      0x1D  /* PDsid version byte */
#define RAW_PD_TYPE    0x1F  /* PDsid type byte */
#define RAW_ARM_F      0x46  /* ARM query F, type */
#define RAW_ARM_H_P    0x48  /* ARM query H, first byte */
#define RAW_ARM_H_Q    0x49  /* ARM query H, second byte */
#define RAW_ARM_V_MAJ  0x56  /* ARM query V, major */
#define RAW_ARM_V_MIN  0x57  /* ARM query V, minor */
#define RAW_ARM_MEM    0x60  /* ARM2SID memory map queries, two bytes each in arm_mem_queries order */

/* ARM config bytes */
#define ARM_Q_TYPE     0x46  /* 'F' */
#define ARM_Q_FILTER   0x48  /* 'H' */
#define ARM_Q_VERSION  0x56  /* 'V' */
#define ARM_CMD_E      0x45  /* 'E' */
#define ARM_CMD_I      0x49  /* 'I' */
#define ARM_SAVE_RAM   0xC0  /* RAM save argument */
#define ARM_W_FILTER   10    /* ms after the H query and after a command */
#define ARM_W_QUERY    2     /* ms after the F and V query */
#define ARM_N_ITEMS    4     /* Filter items */
#define ARM_CMD_M      0x4D  /* Memory map command, only the query arguments are sent with it */
#define ARM_MAP_REG0   4     /* Key reg of the first map slot byte */
#define ARM_MAP_NONE   0     /* Map slot values, names_arm_map order */
#define ARM_MAP_SIDL   1
#define ARM_MAP_SIDR   2
#define ARM_MAP_SFX    3
#define ARM_MAP_SIDM   4
#define ARM_EMU_SID    0     /* Emulation values, names_arm_emulation order */
#define ARM_EMU_SFX    1
#define ARM_EMU_BOTH   2
#define ARM_SLOTS             8  /* Map slots, $D400 $D420 $D500 $D520 $DE00 $DE20 $DF00 $DF20 */
#define ARM_CS2_FIRST_SLOT    4  /* First slot behind CS2 (the IO line on wire), slots 0..3 sit behind CS1 */
#define ARM_SID_SLOTS_WIRE    6  /* Slots below this are SID slots on pin connection wire */
#define ARM_SID_SLOTS_SOCKET  4  /* Slots below this are SID slots on pin connection socket */
#define ARM_W_MEM     1     /* ms after a memory map query */
#define ARM_W_MEM_GAP  10    /* ms after reads of the X and L queries */
#define ARM_N_MEM      4     /* Memory map queries */
#define ARM_ERR_1      0x45  /* 'E', first byte of an error reply */
#define ARM_ERR_2      0x52  /* 'R', second byte of an error reply */

/* Query arguments of the memory map command: 'M' 'X' 'L' 'H' */
static const uint8_t arm_mem_queries[ARM_N_MEM] = { 0x4D, 0x58, 0x4C, 0x48 };

/* SIDEmu config offsets and waits */
#define SE_REG_SEL     0x1E
#define SE_REG_DATA    0x1F
#define SE_WAIT        38    /* Bus cycles after every access */
#define SE_OFF_ID      0xFE

/* SKPico bytes and waits */
#define SK_REG_DATA      0x1D
#define SK_REG_SEL       0x1E
#define SK_REG_MODE      0x1F
#define SK_EXTEND        0xFA  /* Extend config mode, first value that is not profile data */
#define SK_APPLY         0xFE  /* Apply the profile in RAM */
#define SK_ENTER         0xFF  /* Open config mode, written to $1f */
#define SK_LEAVE         0xFD  /* Leave config mode, written to $1f */
#define SK_CFG_SIZE      64
#define SK_VER_SIZE      32
#define SK_VER_CYC       10    /* Bus cycles for the 10 us firmware sleeps */
#define SK_APPLY_MS      5
#define SK_U64_MARK      0x55  /* Version byte 11 of the U64 firmware line */

/* FPGASID registers and cookies */
#define FS_REG_LO        0x19
#define FS_REG_HI        0x1A
#define FS_REG_BIAS      0x1C
#define FS_REG_DIGIFIX   0x1D
#define FS_REG_STEREO    0x1E
#define FS_REG_MODE      0x1F
#define FS_SWAP_MIN_REV  7

/* BackSID */
#define BS_REG_SEL       0x1B
#define BS_REG_RD        0x1F
#define BS_FILTER        0x03
#define BS_WAIT_MS       33
#define BS_TRIES         4

/* TESID registers, write only */
#define TE_REG_FILTER    0x1C
#define TE_REG_WAVE      0x1D
#define TE_REG_KEY2      0x1E
#define TE_REG_KEY1      0x1F
#define TE_FILTER_CMD    0xE0
#define TE_WAVE_CMD      0xC0
#define TE_CMD_CYCLES    30    /* Cycles before each write, TherapSID holds CS 25 us */

/* Text helpers */

static void put(char *buf, size_t len, int *pos, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void put(char *buf, size_t len, int *pos, const char *fmt, ...)
{
  va_list ap;
  int n;
  va_start(ap, fmt);
  if (buf != NULL && (size_t)*pos < len) {
    n = vsnprintf(buf + *pos, len - (size_t)*pos, fmt, ap);
  } else {
    n = vsnprintf(NULL, 0, fmt, ap);
  }
  va_end(ap);
  if (n > 0) *pos += n;
}

static void seterr(char *err, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void seterr(char *err, size_t cap, const char *fmt, ...)
{
  va_list ap;
  if (err == NULL || cap == 0) return;
  va_start(ap, fmt);
  vsnprintf(err, cap, fmt, ap);
  va_end(ap);
}

static int str_ieq(const char *a, const char *b)
{
  for (; *a && *b; a++, b++) {
    char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
    char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
    if (ca != cb) return 0;
  }
  return *a == *b;
}

static int all_digits(const char *s)
{
  if (*s == '\0') return 0;
  for (; *s; s++) if (*s < '0' || *s > '9') return 0;
  return 1;
}

/** Return 1 for the SKPico SID 2 type key, its values differ per firmware line */
static int is_sk_sid2(const CloneKey *key)
{
  return key->access == CLONE_ACC_SK_TYPE && key->reg == 8;
}

/* Chips */

static const struct { uint8_t chip; const char *name; } chip_cli_names[] = {
  { CHIP_PDSID,    "pdsid" },
  { CHIP_ARMSID,   "armsid" },
  { CHIP_ARM2SID,  "arm2sid" },
  { CHIP_SKPICO,   "skpico" },
  { CHIP_SIDEMU,   "sidemu" },
  { CHIP_FPGASID,  "fpgasid" },
  { CHIP_BACKSID,  "backsid" },
  { CHIP_TESID,    "tesid" },
};

const char * cfg_clone_chip_cli_name(uint8_t chip)
{
  for (size_t i = 0; i < ARRAY_LEN(chip_cli_names); i++) {
    if (chip_cli_names[i].chip == chip) return chip_cli_names[i].name;
  }
  return NULL;
}

int cfg_clone_chip_from_name(const char *name, uint8_t *chip)
{
  if (name == NULL || chip == NULL) return -1;
  for (size_t i = 0; i < ARRAY_LEN(chip_cli_names); i++) {
    if (str_ieq(chip_cli_names[i].name, name)) {
      *chip = chip_cli_names[i].chip;
      return 0;
    }
  }
  return -1;
}

int cfg_clone_chip_supported(uint8_t chip)
{
  return chip == CHIP_PDSID || chip == CHIP_ARMSID || chip == CHIP_ARM2SID || chip == CHIP_SIDEMU ||
         chip == CHIP_SKPICO || chip == CHIP_FPGASID || chip == CHIP_BACKSID || chip == CHIP_TESID;
}

int cfg_clone_chip_max_sid(uint8_t chip)
{
  if (chip == CHIP_ARM2SID || chip == CHIP_SKPICO || chip == CHIP_FPGASID) return 2;
  return cfg_clone_chip_supported(chip) ? 1 : 0;
}

/* Keys */

const CloneKey * cfg_clone_key_table_get(size_t *count)
{
  if (count != NULL) *count = CFG_CLONE_KEY_COUNT;
  return cfg_clone_key_table;
}

size_t cfg_clone_chip_keys(uint8_t chip, const CloneKey **out, size_t max)
{
  size_t n = 0;
  for (size_t i = 0; i < CFG_CLONE_KEY_COUNT; i++) {
    if (cfg_clone_key_table[i].chip != chip || !(cfg_clone_key_table[i].flags & CLONE_KEYF_V1)) continue;
    if (out != NULL && n < max) out[n] = &cfg_clone_key_table[i];
    n++;
  }
  return n;
}

/* Names of keys that belong to later versions of the key set */
static int key_is_later(const char *name)
{
  static const char * const exact[] = {
    "paddle", "audio-page",
    "cutoff-curve-multiplier", "cutoff-curve-offset",
    "sid2-address", "mode", "stereo", "unique-id", "clock",
  };
  for (size_t i = 0; i < ARRAY_LEN(exact); i++) {
    if (str_ieq(exact[i], name)) return 1;
  }
  if (strlen(name) > 8 && !strncmp(name, "custom", 6) && name[6] >= '1' && name[6] <= '3' && name[7] == '-') return 1;
  return 0;
}

size_t cfg_clone_chip_keys_line(uint8_t chip, int u64fw, const CloneKey **out, size_t max)
{
  size_t n = 0;
  for (size_t i = 0; i < CFG_CLONE_KEY_COUNT; i++) {
    const CloneKey *k = &cfg_clone_key_table[i];
    if (k->chip != chip || !(k->flags & CLONE_KEYF_V1)) continue;
    if ((k->flags & CLONE_KEYF_U64ONLY) && !u64fw) continue;
    if (out != NULL && n < max) out[n] = k;
    n++;
  }
  return n;
}

int cfg_clone_key_line_check(const CloneKey *key, int u64fw, char *err, size_t cap)
{
  if ((key->flags & CLONE_KEYF_U64ONLY) && !u64fw) {
    seterr(err, cap, "key '%s' exists on SKPico U64 firmware only, this chip runs the regular firmware", key->name);
    return -1;
  }
  return 0;
}

int cfg_clone_pair_line_check(const CloneSetPair *pair, int u64fw, char *err, size_t cap)
{
  const CloneKey *key = pair->key;
  if (cfg_clone_key_line_check(key, u64fw, err, cap) != 0) return -1;
  if (!is_sk_sid2(key)) return 0;
  if (u64fw) {
    if (pair->line == CLONE_NAMES_REGULAR) {
      seterr(err, cap, "%s: %s", key->name, CLONE_SK_U64_FMOPL_TEXT);
      return -1;
    }
    if (pair->value < 0 || pair->value > CLONE_SK_SID2_U64_MAX) {
      seterr(err, cap, "key '%s': value outside 0..%d", key->name, CLONE_SK_SID2_U64_MAX);
      return -1;
    }
    return 0;
  }
  if (pair->line == CLONE_NAMES_U64 || pair->value > key->max) {
    seterr(err, cap, "%s: %s exists on SKPico U64 firmware only, this chip runs the regular firmware", key->name,
           (pair->value >= 0 && pair->value <= CLONE_SK_SID2_U64_MAX) ? names_sk_sid2_u64[pair->value] : "the value");
    return -1;
  }
  return cfg_clone_value_settable(key, pair->value, err, cap);
}

int cfg_clone_pair_needs_u64(const CloneSetPair *pair)
{
  if (pair->key->flags & CLONE_KEYF_U64ONLY) return 1;
  if (!is_sk_sid2(pair->key)) return 0;
  /* none is display only on the regular line */
  return pair->line == CLONE_NAMES_U64 || pair->value == 3 || pair->value > pair->key->max;
}

/** Return 1 for a type key value the U64 line takes by profile write: none and pseudo stereo */
static int sk_profile_type(const CloneSetPair *pair, int u64fw)
{
  return u64fw && is_sk_sid2(pair->key) && pair->value >= 3 && pair->value <= CLONE_SK_SID2_U64_MAX;
}

int cfg_clone_sk_split(const CloneSetPair *types, size_t n_type, const CloneSetPair *raws, size_t n_raw, int u64fw,
                       CloneSetPair *types_out, size_t *n_type_out, CloneSetPair *raws_out, size_t *n_raw_out,
                       char *err, size_t cap)
{
  size_t nt = 0, nr = 0;
  if (n_type + n_raw > CLONE_CHIPS_MAX_KEYS) {
    seterr(err, cap, "more than %d keys in one set", CLONE_CHIPS_MAX_KEYS);
    return -1;
  }
  for (size_t i = 0; i < n_type; i++) {
    if (cfg_clone_pair_line_check(&types[i], u64fw, err, cap) != 0) return -1;
    if (sk_profile_type(&types[i], u64fw)) raws_out[nr++] = types[i];
    else types_out[nt++] = types[i];
  }
  for (size_t i = 0; i < n_raw; i++) {
    if (cfg_clone_pair_line_check(&raws[i], u64fw, err, cap) != 0) return -1;
    raws_out[nr++] = raws[i];
  }
  *n_type_out = nt;
  *n_raw_out = nr;
  return 0;
}

int cfg_clone_sk_sets_profile_type(const CloneSetPair *raws, size_t count)
{
  for (size_t i = 0; i < count; i++) {
    if (raws[i].key->flags & CLONE_KEYF_TYPE) return 1;
  }
  return 0;
}

unsigned cfg_clone_sk_warnings(const CloneRaw *raw, int dualsid)
{
  unsigned bits = 0;
  if (!raw->have[8]) return 0;
  if (raw->u64fw && raw->val[8] >= 4 && raw->val[8] <= CLONE_SK_SID2_U64_MAX) bits |= CLONE_SK_WARN_PST;
  if (dualsid && raw->val[8] == 3) bits |= CLONE_SK_WARN_SID2_NONE;
  return bits;
}

const char * cfg_clone_sk_warning_text(unsigned bit)
{
  if (bit == CLONE_SK_WARN_PST) return "pseudo stereo in one socket uses a single output channel only";
  if (bit == CLONE_SK_WARN_SID2_NONE)
    return "the board has dual SID on for this socket but the chip SID 2 type reads none, writes for SID 2 likely reach SID 1";
  return "unknown warning";
}

int cfg_clone_sk_version_text(const CloneRaw *raw, char *buf, size_t cap)
{
  int pos = 0;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  for (int j = 0; j < SK_VER_SIZE; j++) {
    unsigned tag = (unsigned)(CLONE_TAG_SK_VER + j);
    if (!raw->have[tag] || raw->val[tag] <= 0x20 || raw->val[tag] >= 0x7F) break;
    put(buf, cap, &pos, "%c", raw->val[tag]);
  }
  if (pos == 0) {
    put(buf, cap, &pos, "unknown");
    return -1;
  }
  return 0;
}

int cfg_clone_key_type_sid(const CloneKey *key)
{
  if (key == NULL || !(key->flags & CLONE_KEYF_TYPE)) return 0;
  switch (key->access) {
    case CLONE_ACC_SK_TYPE: return key->reg == 8 ? 2 : 1;
    case CLONE_ACC_FS_TYPE: return key->reg == 2 ? 2 : 1;
    default: return 1;
  }
}

int cfg_clone_value_settable(const CloneKey *key, int32_t value, char *err, size_t cap)
{
  if (key->access == CLONE_ACC_SK_TYPE && (value == 3 || value == 5)) {
    seterr(err, cap, "%s: %s is display only and is not set by this version", key->name, key->names[value]);
    return -1;
  }
  if (key->access == CLONE_ACC_BS_TYPE && value == 1) {
    seterr(err, cap, "%s: mixed is display only and is not set by this version", key->name);
    return -1;
  }
  return 0;
}

int cfg_clone_key_find(uint8_t chip, const char *name, const CloneKey **key)
{
  if (name == NULL) return CLONE_KEY_UNKNOWN;
  for (size_t i = 0; i < CFG_CLONE_KEY_COUNT; i++) {
    const CloneKey *k = &cfg_clone_key_table[i];
    if (k->chip == chip && (k->flags & CLONE_KEYF_V1) && str_ieq(k->name, name)) {
      if (key != NULL) *key = k;
      return 0;
    }
  }
  return key_is_later(name) ? CLONE_KEY_LATER : CLONE_KEY_UNKNOWN;
}

int cfg_clone_key_values_text(const CloneKey *key, char *buf, size_t cap)
{
  int pos = 0;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  switch (key->kind) {
    case CLONE_KEY_ENUM:
    case CLONE_KEY_FLAG:
      for (int v = key->min; v <= key->max; v++) {
        put(buf, cap, &pos, "%s%s", v == key->min ? "" : " ", key->names[v - key->min]);
      }
      if (is_sk_sid2(key)) {
        put(buf, cap, &pos, "; U64 firmware:");
        for (int v = 0; v <= CLONE_SK_SID2_U64_MAX; v++) put(buf, cap, &pos, " %s", names_sk_sid2_u64[v]);
      }
      break;
    case CLONE_KEY_INT:
      put(buf, cap, &pos, "%d..%d", (int)key->min, (int)key->max);
      break;
    case CLONE_KEY_HEX:
      put(buf, cap, &pos, key->max > 0xFFFF ? "$000000..$FFFFFF" : (key->flags & CLONE_KEYF_WIDE) ? "$0000..$FFFF" : "$00..$FF");
      break;
    case CLONE_KEY_VERSION3:
      put(buf, cap, &pos, "major.minor.patch");
      break;
    case CLONE_KEY_STRING:
      put(buf, cap, &pos, "text");
      break;
    default:
      put(buf, cap, &pos, "major.minor");
      break;
  }
  return pos;
}

/**
 * @brief: Append the keys of one chip as text.
 *
 */
static void format_chip_keys(char *buf, size_t cap, int *pos, uint8_t chip)
{
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  size_t n = cfg_clone_chip_keys(chip, keys, ARRAY_LEN(keys));
  char values[256];
  const char *note = "";
  const char *title = "";
  switch (chip) {
    case CHIP_PDSID:   title = "PDSID"; note = "one SID, N = 1"; break;
    case CHIP_ARMSID:  title = "ARMSID"; note = "one SID, N = 1, filters live in chip RAM and are lost at power off"; break;
    case CHIP_ARM2SID: title = "ARM2SID"; note = "N = 1 left channel, N = 2 right channel, filters live in chip RAM"; break;
    case CHIP_SIDEMU:  title = "SIDEmu"; note = "one SID, N = 1, changes stay in chip RAM until --clone-sync"; break;
    case CHIP_SKPICO:  title = "SKPico";
      note = "N is ignored, profile 0, live in chip RAM until --clone-sync, index [10] and [11] differ on U64 firmware"; break;
    case CHIP_FPGASID: title = "FPGASID";
      note = "N is ignored, live values only and never stored, the sid2- keys need FPGA revision 7 or higher"; break;
    case CHIP_BACKSID: title = "BackSID"; note = "one SID, N = 1, the filter type is stored by the chip at once"; break;
    case CHIP_TESID:   title = "TESID";
      note = "one SID, N = 1, write only and lost at power off, the alt- keys not given in a set are sent as off"; break;
    default: break;
  }
  put(buf, cap, pos, "%s (--clone-chip %s): %s\n", title, cfg_clone_chip_cli_name(chip), note);
  if (n > ARRAY_LEN(keys)) n = ARRAY_LEN(keys);
  for (size_t i = 0; i < n; i++) {
    const CloneKey *k = keys[i];
    put(buf, cap, pos, "  %-22s %s", k->name, k->label);
    if (k->flags & CLONE_KEYF_RO) put(buf, cap, pos, " [read only]");
    if (k->flags & CLONE_KEYF_WRITEONLY) put(buf, cap, pos, " [write only]");
    if (k->flags & CLONE_KEYF_DANGER) put(buf, cap, pos, " [!]");
    put(buf, cap, pos, "\n");
    cfg_clone_key_values_text(k, values, sizeof values);
    put(buf, cap, pos, "  %-22s values: %s\n", "", values);
  }
}

int cfg_clone_format_keys(char *buf, size_t cap, uint8_t chip)
{
  static const uint8_t chips[] = { CHIP_PDSID, CHIP_ARMSID, CHIP_ARM2SID, CHIP_SIDEMU,
                                   CHIP_SKPICO, CHIP_FPGASID, CHIP_BACKSID, CHIP_TESID };
  int pos = 0;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  for (size_t i = 0; i < ARRAY_LEN(chips); i++) {
    if (chip != 0 && chip != chips[i]) continue;
    if (pos > 0) put(buf, cap, &pos, "\n");
    format_chip_keys(buf, cap, &pos, chips[i]);
  }
  return pos;
}

/* Values */

int cfg_clone_key_parse_value(const CloneKey *key, const char *text, int32_t *out, char *err, size_t cap)
{
  char values[256];
  char *end = NULL;
  long v;
  if (key == NULL || text == NULL || out == NULL) return -1;
  if (key->kind == CLONE_KEY_ENUM || key->kind == CLONE_KEY_FLAG) {
    int max = is_sk_sid2(key) ? CLONE_SK_SID2_U64_MAX : (int)key->max;
    for (int i = key->min; i <= key->max; i++) {
      if (str_ieq(key->names[i - key->min], text)) { *out = i; return 0; }
    }
    if (is_sk_sid2(key)) {
      for (int i = 0; i <= max; i++) {
        if (str_ieq(names_sk_sid2_u64[i], text)) { *out = i; return 0; }
      }
    }
    if (all_digits(text) && strlen(text) < 9) {
      v = strtol(text, &end, 10);
      if (v >= key->min && v <= max) { *out = (int32_t)v; return 0; }
      seterr(err, cap, "%s: index %ld is outside %d..%d", key->name, v, (int)key->min, max);
      return -1;
    }
  } else if (key->kind == CLONE_KEY_INT) {
    v = strtol(text, &end, 0);
    if (*text != '\0' && end != text && *end == '\0') {
      if (v >= key->min && v <= key->max) { *out = (int32_t)v; return 0; }
      seterr(err, cap, "%s: %ld is outside %d..%d", key->name, v, (int)key->min, (int)key->max);
      return -1;
    }
  }
  cfg_clone_key_values_text(key, values, sizeof values);
  seterr(err, cap, "%s: '%s' is not a valid value, use: %s", key->name, text, values);
  return -1;
}

int cfg_clone_parse_pair(uint8_t chip, const char *arg, CloneSetPair *pair, char *err, size_t cap)
{
  char name[48];
  const char *eq;
  const CloneKey *key = NULL;
  size_t len;
  int rc;
  if (arg == NULL || pair == NULL) return -1;
  eq = strchr(arg, '=');
  if (eq == NULL) {
    seterr(err, cap, "'%s' is not KEY=VALUE", arg);
    return -1;
  }
  len = (size_t)(eq - arg);
  if (len == 0 || len >= sizeof name) {
    seterr(err, cap, "'%s' has no usable key name", arg);
    return -1;
  }
  memcpy(name, arg, len);
  name[len] = '\0';
  rc = cfg_clone_key_find(chip, name, &key);
  if (rc == CLONE_KEY_LATER) {
    seterr(err, cap, "key '%s' is not available in this version", name);
    return -1;
  }
  if (rc != 0) {
    seterr(err, cap, "unknown key '%s' for %s, list them with --clone-keys %s", name,
           cfg_clone_chip_cli_name(chip) ? cfg_clone_chip_cli_name(chip) : "CHIP",
           cfg_clone_chip_cli_name(chip) ? cfg_clone_chip_cli_name(chip) : "CHIP");
    return -1;
  }
  if (key->flags & CLONE_KEYF_RO) {
    seterr(err, cap, "key '%s' is read only", name);
    return -1;
  }
  if (cfg_clone_key_parse_value(key, eq + 1, &pair->value, err, cap) != 0) return -1;
  pair->line = CLONE_NAMES_ANY;
  if (is_sk_sid2(key)) {
    /* Values from 4 up have one name per line,
     * a line check decides after the profile read */
    if (!all_digits(eq + 1) && pair->value >= 4)
      pair->line = str_ieq(names_sk_sid2_u64[pair->value], eq + 1) ? CLONE_NAMES_U64 : CLONE_NAMES_REGULAR;
  } else if (cfg_clone_value_settable(key, pair->value, err, cap) != 0) {
    return -1;
  }
  pair->key = key;
  return 0;
}

int cfg_clone_check_pairs(const CloneSetPair *pairs, size_t count, char *err, size_t cap)
{
  if (count > CLONE_CHIPS_MAX_KEYS) {
    seterr(err, cap, "more than %d keys in one set", CLONE_CHIPS_MAX_KEYS);
    return -1;
  }
  for (size_t i = 0; i < count; i++) {
    for (size_t j = i + 1; j < count; j++) {
      if (pairs[i].key == pairs[j].key) {
        seterr(err, cap, "key '%s' is given twice", pairs[i].key->name);
        return -1;
      }
    }
  }
  return 0;
}

int cfg_clone_key_format_value_ex(const CloneKey *key, int32_t value, int u64fw, char *buf, size_t cap)
{
  int pos = 0;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  /* A string value has no number, cfg_clone_key_format_raw() formats it */
  if (key->kind == CLONE_KEY_STRING || (value < 0 && !(key->kind == CLONE_KEY_INT && key->min < 0))) {
    put(buf, cap, &pos, "unknown");
    return pos;
  }
  switch (key->kind) {
    case CLONE_KEY_ENUM:
    case CLONE_KEY_FLAG:
      if (u64fw && is_sk_sid2(key) && value >= 0 && value <= CLONE_SK_SID2_U64_MAX) {
        put(buf, cap, &pos, "%s", names_sk_sid2_u64[value]);
      } else if (value >= key->min && value <= key->max) {
        put(buf, cap, &pos, "%s", key->names[value - key->min]);
      } else {
        put(buf, cap, &pos, "unknown");
      }
      break;
    case CLONE_KEY_INT:
      put(buf, cap, &pos, "%d", (int)value);
      break;
    case CLONE_KEY_HEX:
      /* PDsid version byte: hex and decimal */
      if (key->access == CLONE_ACC_PD_FW) put(buf, cap, &pos, "$%02X %d", (unsigned)value, (int)value);
      else if (key->max > 0xFFFF) put(buf, cap, &pos, "$%06X", (unsigned)value);
      else if (key->flags & CLONE_KEYF_WIDE) put(buf, cap, &pos, "$%04X", (unsigned)value);
      else put(buf, cap, &pos, "$%02X", (unsigned)value);
      break;
    case CLONE_KEY_VERSION3:
      put(buf, cap, &pos, "%d.%d.%d", (int)(value >> 16), (int)((value >> 8) & 0xFF), (int)(value & 0xFF));
      break;
    default:
      put(buf, cap, &pos, "%d.%d", (int)(value >> 8), (int)(value & 0xFF));
      break;
  }
  return pos;
}

int cfg_clone_key_format_value(const CloneKey *key, int32_t value, char *buf, size_t cap)
{
  return cfg_clone_key_format_value_ex(key, value, 0, buf, cap);
}

/**
 * @brief: Return 1 for error reply of a memory map query. M query
 * answers 'E' in its first byte, others answer 'E' 'R'.
 *
 */
static int arm_mem_error(int query, uint8_t p, uint8_t q)
{
  return p == ARM_ERR_1 && (query == 0 || q == ARM_ERR_2);
}

/**
 * @brief: Return raw value of an ARM filter or memory map key that cannot
 * be decoded: item nibble, map nibble or a byte of an error reply.
 *
 * @return: 0..255, or -1 for another key
 */
static int arm_unknown_raw(const CloneKey *key, const CloneRaw *raw)
{
  if (key->access == CLONE_ACC_ARM_FILTER) {
    uint8_t byte = raw->val[(key->reg < 2) ? RAW_ARM_H_P : RAW_ARM_H_Q];
    return (key->reg & 1) ? (byte & 0x0F) : (byte >> 4);
  }
  if (key->access == CLONE_ACC_ARM_MEM) {
    unsigned first = RAW_ARM_MEM + (key->reg & ~1u);
    uint8_t byte = raw->val[RAW_ARM_MEM + key->reg];
    if (arm_mem_error(key->reg / 2, raw->val[first], raw->val[first + 1])) return byte;
    return (byte & key->mask) >> key->shift;
  }
  return -1;
}

/** Return the decoded value of an ARM2SID key by name, -1 when unknown */
static int32_t arm_value(const char *name, const CloneRaw *raw)
{
  const CloneKey *key = NULL;
  int32_t v = -1;
  if (cfg_clone_key_find(CHIP_ARM2SID, name, &key) != 0 || cfg_clone_key_decode(key, raw, &v) != 0) return -1;
  return v;
}

/** Return the slot 0..7 of an ARM2SID memory map key, -1 for another key */
static int arm_map_slot(const CloneKey *key)
{
  if (key->chip != CHIP_ARM2SID || key->access != CLONE_ACC_ARM_MEM || key->reg < ARM_MAP_REG0) return -1;
  return (key->reg - ARM_MAP_REG0) * 2 + (key->shift != 0);
}

/** Return the stored nibble of a map slot key, -1 without a reply or on an error reply */
static int arm_map_stored(const CloneKey *key, const CloneRaw *raw)
{
  unsigned first = RAW_ARM_MEM + (key->reg & ~1u);
  if (!raw->have[first] || !raw->have[first + 1] ||
      arm_mem_error(key->reg / 2, raw->val[first], raw->val[first + 1])) return -1;
  return (raw->val[RAW_ARM_MEM + key->reg] & key->mask) >> key->shift;
}

/** Return number of SID slots of a pin connection, slots above are sfx slots */
static int arm_sid_slots(int connection)
{
  return connection ? ARM_SID_SLOTS_SOCKET : ARM_SID_SLOTS_WIRE;
}

/**
 * @brief: Return a map value the vendor configurator shows for a map slot
 * key, from pin connection, emulation mode and stored nibble.
 *
 * @return: 0..4 in names_arm_map order, -1 for another key or a missing value
 */
static int arm_map_shown(const CloneKey *key, const CloneRaw *raw)
{
  int slot = arm_map_slot(key);
  int stored = (slot < 0) ? -1 : arm_map_stored(key, raw);
  int emu = (int)arm_value("emulation", raw);
  int socket = (int)arm_value("connection", raw);
  int sid_slots;
  if (stored < 0 || emu < 0 || socket < 0) return -1;
  sid_slots = arm_sid_slots(socket);
  /* Show none for the slots without a pin on socket */
  if (socket && (slot & 3)) return ARM_MAP_NONE;
  if (emu == ARM_EMU_BOTH && slot < sid_slots) return (slot == 0) ? ARM_MAP_SIDL : ARM_MAP_NONE;
  if (emu != ARM_EMU_SID && slot >= sid_slots) return ARM_MAP_SFX;
  /* Show sid-l for $D400 storing sid-r or sid-m outside mode sid */
  if (slot == 0 && emu != ARM_EMU_SID && (stored == ARM_MAP_SIDR || stored == ARM_MAP_SIDM)) return ARM_MAP_SIDL;
  return (stored <= ARM_MAP_SIDM) ? stored : ARM_MAP_NONE;
}

/** Return 1 for a memory map key the vendor configurator dims
 *  in emulation mode of raw */
static int arm_dimmed(const CloneKey *key, const CloneRaw *raw)
{
  int emu = (int)arm_value("emulation", raw);
  int socket = (int)arm_value("connection", raw);
  int slot = arm_map_slot(key);
  if (key->chip != CHIP_ARM2SID || key->access != CLONE_ACC_ARM_MEM || emu < 0) return 0;
  if (!strcmp(key->name, "ntsc-fm-ref")) return emu == ARM_EMU_SID;
  if (!strcmp(key->name, "downmix")) return emu == ARM_EMU_SFX && arm_value("downmix", raw) >= 0;
  if (slot < 0 || emu != ARM_EMU_SFX || socket < 0 || arm_map_shown(key, raw) < 0) return 0;
  return slot < arm_sid_slots(socket) && !(socket && (slot & 3));
}

/** Return 1 for an ARM filter key read with a nibble outside its range */
static int arm_filter_outside(const CloneKey *key, const CloneRaw *raw)
{
  int32_t v = -1;
  return key->access == CLONE_ACC_ARM_FILTER && cfg_clone_key_decode(key, raw, &v) == 0 && v < 0;
}

int cfg_clone_key_format_raw(const CloneKey *key, const CloneRaw *raw, char *buf, size_t cap)
{
  int32_t v = -1;
  if (key->kind == CLONE_KEY_STRING) {
    cfg_clone_sk_version_text(raw, buf, cap);
    return (int)(buf != NULL && cap > 0 ? strlen(buf) : 0);
  }
  if (cfg_clone_key_decode(key, raw, &v) != 0) {
    v = -1;
  } else if (arm_map_shown(key, raw) >= 0) {
    v = arm_map_shown(key, raw);
  } else if (v < 0) {
    int r = arm_unknown_raw(key, raw);
    if (r >= 0) {
      int pos = 0;
      if (buf != NULL && cap > 0) buf[0] = '\0';
      put(buf, cap, &pos, "unknown($%02X)", (unsigned)r);
      return pos;
    }
  }
  return cfg_clone_key_format_value_ex(key, v, raw->u64fw, buf, cap);
}

int cfg_clone_arm_right_failed(uint8_t chip, int sid, const CloneBusResult *res)
{
  return chip == CHIP_ARM2SID && sid == 2 && !res->ok && res->stage == CLONE_STAGE_ENTER &&
         strstr(res->error, "expect failed") != NULL;
}

int cfg_clone_arm_emulation(const CloneRaw *raw)
{
  return (int)arm_value("emulation", raw);
}

/** Return shown map value of ARM2SID map key name in raw, -1 when unknown */
static int arm_shown_by_name(const char *name, const CloneRaw *raw)
{
  const CloneKey *key = NULL;
  if (cfg_clone_key_find(CHIP_ARM2SID, name, &key) != 0) return -1;
  return arm_map_shown(key, raw);
}

int cfg_clone_arm_right_text(const CloneRaw *left, char *buf, size_t cap)
{
  int emu = (left == NULL) ? -1 : cfg_clone_arm_emulation(left);
  int socket = (left == NULL) ? -1 : (int)arm_value("connection", left);
  int sid1 = (left == NULL) ? -1 : arm_shown_by_name("map0", left);
  int sid2 = (left == NULL) ? -1 : arm_shown_by_name("map4", left);
  int pos = 0;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  if (emu < ARM_EMU_SFX || emu > ARM_EMU_BOTH) return -1;
  if (socket == 1 && sid1 >= 0 && sid2 >= 0) {
    put(buf, cap, &pos, "ARM2SID emulation mode reads %s on pin connection socket: the vendor configurator shows "
        "SID/1 (map0) %s and SID/2 (map4) %s, SID/2 is the other socket and SID 2 of this socket has no SID, "
        "this session wrote nothing. Use N = 1", names_arm_emulation[emu], names_arm_map[sid1], names_arm_map[sid2]);
    return 0;
  }
  put(buf, cap, &pos, "ARM2SID emulation mode reads %s: no SID answers on the SID 2 (right) channel in this mode, "
      "this session wrote nothing. Use N = 1", names_arm_emulation[emu]);
  return 0;
}

/** Return the role a map slot plays in raw: 0..4 in names_arm_map order, none for a dimmed slot, -1 without a value */
static int arm_slot_role(const CloneRaw *raw, int slot)
{
  char name[8];
  const CloneKey *key = NULL;
  snprintf(name, sizeof name, "map%d", slot);
  if (cfg_clone_key_find(CHIP_ARM2SID, name, &key) != 0) return -1;
  if (arm_dimmed(key, raw)) return ARM_MAP_NONE;
  return arm_map_shown(key, raw);
}

int cfg_clone_arm_cs2_text(const CloneRaw *map, int socket, int sid, char *buf, size_t cap)
{
  int emu = (map == NULL) ? -1 : cfg_clone_arm_emulation(map);
  int connection = (map == NULL) ? -1 : (int)arm_value("connection", map);
  int pos = 0, total = 0, role;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  if (emu < 0 || connection < 0) return -1;
  /* SID 1 of socket 1 sits on CS1, SID 2 of socket 1 needs a SID role in map1 */
  if (socket == 1 && sid != 2) return -1;
  if (socket == 1 && (arm_slot_role(map, 1) == ARM_MAP_SIDL || arm_slot_role(map, 1) == ARM_MAP_SIDR ||
                      arm_slot_role(map, 1) == ARM_MAP_SIDM)) return -1;
  /* Count roles on slots behind CS2 */
  for (int slot = ARM_CS2_FIRST_SLOT; slot < ARM_SLOTS; slot++) {
    role = arm_slot_role(map, slot);
    if (role > ARM_MAP_NONE) total++;
  }
  if (total == 0) return -1;
  put(buf, cap, &pos, "ARM2SID socket %d%s has no config endpoint: the map read through socket 1 SID 1 "
      "(pin connection %s, emulation mode %s) places ", socket, (socket == 1) ? " SID 2" : "",
      names_arm_connection[connection], names_arm_emulation[emu]);
  /* One entry per role, with the slots that hold it */
  for (int r = ARM_MAP_SIDL, named = 0; r <= ARM_MAP_SIDM; r++) {
    int first = 1;
    for (int slot = ARM_CS2_FIRST_SLOT; slot < ARM_SLOTS; slot++) {
      if (arm_slot_role(map, slot) != r) continue;
      if (first) put(buf, cap, &pos, "%s%s (", named ? ", " : "", names_arm_map[r]);
      put(buf, cap, &pos, "%smap%d", first ? "" : ", ", slot);
      first = 0;
    }
    if (!first) {
      put(buf, cap, &pos, ")");
      named++;
    }
  }
  put(buf, cap, &pos, " on CS2, the chip select of the second socket, and an adapter in socket 2 carries only "
      "CS2 and an address. Configure the chip through socket 1 SID 1, nothing was written");
  return total;
}

int cfg_clone_arm_map_note(const CloneKey * const *keys, size_t count, const CloneRaw *raw, char *buf, size_t cap)
{
  int emu = cfg_clone_arm_emulation(raw);
  int socket = (int)arm_value("connection", raw);
  int pos = 0, named = 0, part = 0;
  if (buf != NULL && cap > 0) buf[0] = '\0';
  /* Name map slots storing another value than the vendor configurator shows */
  for (size_t i = 0; i < count; i++) {
    int shown = arm_map_shown(keys[i], raw);
    int stored = (shown < 0) ? -1 : arm_map_stored(keys[i], raw);
    if (shown < 0 || stored == shown) continue;
    put(buf, cap, &pos, "%s %s=", part ? "" : "the chip stores", keys[i]->name);
    if (stored <= ARM_MAP_SIDM) put(buf, cap, &pos, "%s", names_arm_map[stored]);
    else put(buf, cap, &pos, "$%02X", (unsigned)stored);
    part++;
  }
  if (part) put(buf, cap, &pos, ", the values above are the vendor configurator view of emulation mode %s on pin "
                "connection %s", names_arm_emulation[emu], names_arm_connection[socket]);
  named += part;
  /* Name keys the vendor configurator dims */
  part = 0;
  for (size_t i = 0; i < count; i++) {
    if (!arm_dimmed(keys[i], raw)) continue;
    if (!part) put(buf, cap, &pos, "%sunused in emulation mode %s:", named ? "; " : "", names_arm_emulation[emu]);
    put(buf, cap, &pos, " %s", keys[i]->name);
    part++;
  }
  named += part;
  /* Name filter items outside their range,
   * the vendor configurator shows a middle value */
  for (size_t i = 0; i < count; i++) {
    int nibble, add;
    if (!arm_filter_outside(keys[i], raw)) continue;
    /* Print signed nibble, key range is -max/2..+max/2 */
    nibble = arm_unknown_raw(keys[i], raw);
    add = (int)(keys[i]->max / 2);
    put(buf, cap, &pos,
        "%s%s stores nibble $%X (signed %+d) outside its range %+d..%+d, the vendor configurator shows %s",
        named ? "; " : "", keys[i]->name, (unsigned)nibble, nibble >= 8 ? nibble - 16 : nibble, -add, add,
        keys[i]->names[add]);
    named++;
  }
  return named;
}

size_t cfg_clone_arm_note_keys(const CloneKey **keys, size_t count, size_t max)
{
  static const char * const need[] = { "emulation", "connection" };
  int mem = 0;
  for (size_t i = 0; i < count; i++)
    if (keys[i]->chip == CHIP_ARM2SID && keys[i]->access == CLONE_ACC_ARM_MEM) mem = 1;
  if (!mem) return count;
  for (size_t i = 0; i < ARRAY_LEN(need); i++) {
    const CloneKey *key = NULL;
    size_t j = 0;
    if (cfg_clone_key_find(CHIP_ARM2SID, need[i], &key) != 0) continue;
    while (j < count && keys[j] != key) j++;
    if (j == count && count < max) keys[count++] = key;
  }
  return count;
}

/* ARM filter items: key item number, $1f command base and offset added to a value */
static const struct { int max; int add; uint8_t base; } arm_items[ARM_N_ITEMS] = {
  { 14, 7, 0x80 },  /* 6581 strength */
  { 2,  1, 0x90 },  /* 6581 lowest */
  { 6,  3, 0xA0 },  /* 8580 central */
  { 6,  3, 0xB0 },  /* 8580 lowest */
};

uint8_t cfg_clone_arm_encode(int item, int value)
{
  if (item < 0 || item >= ARM_N_ITEMS) return 0;
  return (uint8_t)(((value - arm_items[item].add) & 15) | arm_items[item].base);
}

int cfg_clone_arm_decode(int item, uint8_t p, uint8_t q)
{
  int v;
  if (item < 0 || item >= ARM_N_ITEMS) return -1;
  switch (item) {
    case 0:  v = ((p >> 4) + 7) & 15; break;
    case 1:  v = ((p & 15) + 1) & 15; break;
    case 2:  v = ((q >> 4) + 3) & 15; break;
    default: v = ((q & 15) + 3) & 15; break;
  }
  return v <= arm_items[item].max ? v : -1;
}

int cfg_clone_bs_filter(const CloneRaw *raw)
{
  int prev = 0xFF;
  for (int i = 0; i < BS_TRIES; i++) {
    int val;
    if (!raw->have[CLONE_TAG_BS_TRY + i]) break;
    val = raw->val[CLONE_TAG_BS_TRY + i];
    if (val == prev && val <= 2) return val;
    prev = val;
  }
  return -1;
}

/** Return the tag of a FPGASID config register of SID s */
static unsigned fs_tag(int sid, unsigned reg)
{
  return (unsigned)CLONE_TAG_FS_SID(sid) + reg;
}

/** Decode one FPGASID key from the image */
static int decode_fpgasid(const CloneKey *key, const CloneRaw *raw, int32_t *value)
{
  unsigned s = key->reg;
  unsigned reg;
  switch (key->access) {
    case CLONE_ACC_FS_TYPE:
      if (!raw->have[fs_tag((int)s, FS_REG_MODE)]) return -1;
      *value = raw->val[fs_tag((int)s, FS_REG_MODE)] & 1;
      return 0;
    case CLONE_ACC_FS_1F:
    case CLONE_ACC_FS_1E:
      reg = (key->access == CLONE_ACC_FS_1F) ? FS_REG_MODE : FS_REG_STEREO;
      if (!raw->have[fs_tag((int)s, reg)]) return -1;
      *value = (raw->val[fs_tag((int)s, reg)] & key->mask) >> key->shift;
      return 0;
    case CLONE_ACC_FS_1C:
      if (!raw->have[fs_tag((int)s, FS_REG_BIAS)]) return -1;
      *value = raw->val[fs_tag((int)s, FS_REG_BIAS)] & 0x0F;
      if (*value >= 8) *value -= 16;
      return 0;
    case CLONE_ACC_FS_1D:
      *value = -1;
      return 0;
    case CLONE_ACC_FS_LEDS:
      if (!raw->have[fs_tag(1, FS_REG_STEREO)]) return -1;
      *value = (raw->val[fs_tag(1, FS_REG_STEREO)] >> 7) & 1;
      if (raw->have[fs_tag(2, FS_REG_STEREO)]) *value |= ((raw->val[fs_tag(2, FS_REG_STEREO)] >> 7) & 1) << 1;
      return 0;
    case CLONE_ACC_FS_DIAG: {
      int32_t v = 0;
      for (unsigned i = 0; i < key->shift; i++) {
        unsigned r = key->reg + i;
        if (!raw->have[r]) return -1;
        if (key->mask == 1) v |= (int32_t)raw->val[r] << (8 * i);
        else v = (v << 8) | raw->val[r];
      }
      *value = v;
      return 0;
    }
    default:
      return -1;
  }
}

int cfg_clone_key_decode(const CloneKey *key, const CloneRaw *raw, int32_t *value)
{
  uint8_t r;
  switch (key->access) {
    case CLONE_ACC_SK_VER:
      if (!raw->have[CLONE_TAG_SK_VER]) return -1;
      *value = 0;  /* Text is in the image, see cfg_clone_sk_version_text() */
      return 0;
    case CLONE_ACC_SK_TYPE:
    case CLONE_ACC_SK_CFG: {
      unsigned idx = key->reg;
      if (key->access == CLONE_ACC_SK_CFG && raw->u64fw && key->mask != 0) idx = key->mask;
      if (!raw->have[idx]) return -1;
      *value = raw->val[idx];
      return 0;
    }
    case CLONE_ACC_FS_TYPE:
    case CLONE_ACC_FS_1C:
    case CLONE_ACC_FS_1D:
    case CLONE_ACC_FS_1E:
    case CLONE_ACC_FS_1F:
    case CLONE_ACC_FS_LEDS:
    case CLONE_ACC_FS_DIAG:
      return decode_fpgasid(key, raw, value);
    case CLONE_ACC_BS_TYPE:
      if (!raw->have[CLONE_TAG_BS_TRY]) return -1;
      *value = cfg_clone_bs_filter(raw);
      return 0;
    case CLONE_ACC_BS_INFO:
      if (key->kind == CLONE_KEY_VERSION3) {
        if (!raw->have[0x40] || !raw->have[0x41] || !raw->have[0x42]) return -1;
        *value = (raw->val[0x40] << 16) | (raw->val[0x41] << 8) | raw->val[0x42];
        return 0;
      }
      if (!raw->have[key->reg]) return -1;
      *value = raw->val[key->reg];
      return 0;
    case CLONE_ACC_PD_TYPE:
      if (!raw->have[RAW_PD_TYPE]) return -1;
      *value = raw->val[RAW_PD_TYPE] & 1;
      return 0;
    case CLONE_ACC_PD_FW:
      if (!raw->have[RAW_PD_FW]) return -1;
      *value = raw->val[RAW_PD_FW];
      return 0;
    case CLONE_ACC_ARM_TYPE:
      if (!raw->have[RAW_ARM_F]) return -1;
      r = raw->val[RAW_ARM_F];
      *value = (r == 0x36) ? 0 : (r == 0x38) ? 1 : -1;
      return 0;
    case CLONE_ACC_ARM_FILTER:
      if (!raw->have[RAW_ARM_H_P] || !raw->have[RAW_ARM_H_Q]) return -1;
      *value = cfg_clone_arm_decode(key->reg, raw->val[RAW_ARM_H_P], raw->val[RAW_ARM_H_Q]);
      return 0;
    case CLONE_ACC_ARM_FW:
      if (!raw->have[RAW_ARM_V_MAJ] || !raw->have[RAW_ARM_V_MIN]) return -1;
      *value = (raw->val[RAW_ARM_V_MAJ] << 8) | raw->val[RAW_ARM_V_MIN];
      return 0;
    case CLONE_ACC_ARM_MEM: {
      unsigned first = RAW_ARM_MEM + (key->reg & ~1u);
      int v;
      if (!raw->have[first] || !raw->have[first + 1]) return -1;
      if (arm_mem_error(key->reg / 2, raw->val[first], raw->val[first + 1])) {
        *value = -1;
        return 0;
      }
      v = (raw->val[RAW_ARM_MEM + key->reg] & key->mask) >> key->shift;
      /* Map emulation mode 3 to SFX */
      if (key->reg == 0 && key->shift == 0 && v == 3) v = 1;
      *value = (v <= key->max) ? v : -1;
      return 0;
    }
    case CLONE_ACC_SE_MODEL:
      if (!raw->have[0x00]) return -1;
      *value = raw->val[0x00] & 7;
      return 0;
    case CLONE_ACC_SE_REG:
      if (!raw->have[key->reg]) return -1;
      if (key->flags & CLONE_KEYF_WIDE) {
        if (!raw->have[key->reg + 1]) return -1;
        *value = (raw->val[key->reg] << 8) | raw->val[key->reg + 1];
        return 0;
      }
      *value = (raw->val[key->reg] & key->mask) >> key->shift;
      return 0;
    default:
      return -1;
  }
}

/* SIDEmu byte rules */

int cfg_clone_sidemu_write_off_ok(uint8_t off)
{
  return off == 0x00 || off == 0x01 || off == 0x08;
}

int cfg_clone_sidemu_byte_ok(uint8_t off, uint8_t old_val, uint8_t new_val)
{
  switch (off) {
    case 0x00: return (new_val & 0x07) == (old_val & 0x07);  /* Model bits stay */
    case 0x01: return (new_val & 0xFC) == (old_val & 0xFC);  /* Only LEDs and speech */
    case 0x08: return 1;
    default:   return 0;
  }
}

/* Plan builder */

typedef enum Block { BLK_ENTER = 0, BLK_BODY, BLK_EXIT } Block;

typedef struct Builder {
  CloneChipPlan *p;
  int block;
  int overflow;
} Builder;

static void bstep(Builder *b, CloneStep s)
{
  CloneStep *arr;
  size_t *n;
  size_t max;
  if (b->block == BLK_ENTER) { arr = b->p->enter; n = &b->p->n_enter; max = CLONE_CHIPS_MAX_ENTER; }
  else if (b->block == BLK_BODY) { arr = b->p->body; n = &b->p->n_body; max = CLONE_CHIPS_MAX_BODY; }
  else { arr = b->p->exit; n = &b->p->n_exit; max = CLONE_CHIPS_MAX_EXIT; }
  if (*n >= max) { b->overflow = 1; return; }
  arr[(*n)++] = s;
  if (s.type == CLONE_STEP_R && b->block != BLK_EXIT) b->p->n_reads++;
}

static void bw(Builder *b, uint8_t off, uint8_t val, uint32_t cyc)
{
  CloneStep s = CLONE_W(off, val, cyc);
  bstep(b, s);
}

static void br(Builder *b, uint8_t off, uint32_t cyc)
{
  CloneStep s = CLONE_R(off, cyc);
  bstep(b, s);
}

static void bcyc(Builder *b, uint32_t cyc)
{
  CloneStep s = CLONE_CYC(cyc);
  bstep(b, s);
}

static void bms(Builder *b, uint32_t ms)
{
  CloneStep s = CLONE_MS(ms);
  bstep(b, s);
}

static void bexpect(Builder *b, uint8_t val)
{
  CloneStep s = CLONE_EXPECT(val);
  bstep(b, s);
}

/** Record the index of an upcoming read under a tag */
static void btag(Builder *b, uint8_t tag, int phase, uint8_t count)
{
  CloneChipPlan *p = b->p;
  if (p->n_tags >= CLONE_CHIPS_MAX_TAGS) { b->overflow = 1; return; }
  p->tags[p->n_tags].tag = tag;
  p->tags[p->n_tags].phase = (uint8_t)phase;
  p->tags[p->n_tags].count = count;
  p->tags[p->n_tags].idx = (uint16_t)p->n_reads;
  p->n_tags++;
}

static void binit(Builder *b, CloneChipPlan *p, uint8_t chip)
{
  memset(p, 0, sizeof *p);
  p->chip = chip;
  b->p = p;
  b->block = BLK_ENTER;
  b->overflow = 0;
}

/* PDsid blocks */

static void pd_enter(Builder *b)
{
  bw(b, 0x1D, 0x50, 6); bcyc(b, 4); bw(b, 0x1E, 0x44, 6); bcyc(b, 4);
  br(b, 0x1E, 6); bexpect(b, 0x53);
}

static void pd_exit(Builder *b)
{
  b->block = BLK_EXIT;
  bw(b, 0x1D, 0x00, 6);
}

/* ARM blocks */

static void arm_id(Builder *b)
{
  bw(b, 0x1D, 0x53, 6); bw(b, 0x1E, 0x49, 6); bw(b, 0x1F, 0x44, 6); bms(b, 10);
  br(b, 0x1B, 4); bexpect(b, 0x4E); br(b, 0x1C, 4); bexpect(b, 0x4F);
}

static void arm_q(Builder *b, uint8_t arg, uint32_t wait)
{
  bw(b, 0x1F, arg, 6); bw(b, 0x1E, ARM_CMD_I, 6); bms(b, wait);
}

/** Query the ARM2SID memory map, arg is one of arm_mem_queries */
static void arm_mem_q(Builder *b, uint8_t arg, uint32_t wait)
{
  bw(b, 0x1F, arg, 6); bw(b, 0x1E, ARM_CMD_M, 6); bms(b, wait);
}

static void arm_cmd(Builder *b, uint8_t arg, uint32_t wait)
{
  bw(b, 0x1F, arg, 6); bw(b, 0x1E, ARM_CMD_E, 6); bms(b, wait);
}

static void arm_exit(Builder *b)
{
  b->block = BLK_EXIT;
  bw(b, 0x1D, 0x00, 6);
}

/* SIDEmu blocks */

static void se_enter(Builder *b)
{
  bw(b, SE_REG_SEL, 0x42, 6); bcyc(b, SE_WAIT); bw(b, SE_REG_SEL, 0x45, 6); bcyc(b, SE_WAIT);
  bw(b, SE_REG_SEL, SE_OFF_ID, 6); bcyc(b, SE_WAIT); bw(b, SE_REG_DATA, 0x00, 6); bcyc(b, SE_WAIT);
  br(b, SE_REG_DATA, 6); bexpect(b, 0x53); bcyc(b, SE_WAIT);
}

static void se_exit(Builder *b)
{
  b->block = BLK_EXIT;
  bw(b, SE_REG_SEL, 0x42, 6); bcyc(b, SE_WAIT); bw(b, SE_REG_SEL, 0x60, 6); bcyc(b, SE_WAIT);
}

/** Read one offset, guard when expect is 0..255, tag the read when phase is 0 or 1 */
static void se_rd(Builder *b, uint8_t off, int expect, int phase)
{
  bw(b, SE_REG_SEL, off, 6); bcyc(b, SE_WAIT);
  if (phase >= 0) btag(b, off, phase, 1);
  br(b, SE_REG_DATA, 6);
  if (expect >= 0) bexpect(b, (uint8_t)expect);
  bcyc(b, SE_WAIT);
}

static void se_wr(Builder *b, uint8_t off, uint8_t val)
{
  bw(b, SE_REG_SEL, off, 6); bcyc(b, SE_WAIT); bw(b, SE_REG_DATA, val, 6); bcyc(b, SE_WAIT);
}

/* SKPico blocks */

static const uint8_t sk_signature[6] = { 0x53, 0x4B, 0x10, 0x09, 0x03, 0x0F };

static void sk_ext(Builder *b)
{
  bw(b, SK_REG_DATA, SK_EXTEND, 6);
}

/** Leave config mode, with_ms adds the wait after an apply */
static void sk_exit(Builder *b, int with_ms)
{
  b->block = BLK_EXIT;
  bw(b, SK_REG_MODE, SK_LEAVE, 6);
  if (with_ms) bms(b, SK_APPLY_MS);
}

/** Enter, version string with the identity check, profile select and 64 reads, leave */
static void sk_read_session(Builder *b)
{
  bw(b, SK_REG_MODE, SK_ENTER, 6); sk_ext(b);
  bcyc(b, SK_VER_CYC); sk_ext(b);
  for (int j = 0; j < SK_VER_SIZE; j++) {
    bw(b, SK_REG_SEL, (uint8_t)(224 + j), 6); bcyc(b, SK_VER_CYC);
    btag(b, (uint8_t)(CLONE_TAG_SK_VER + j), 0, 1); br(b, SK_REG_DATA, 4);
    if (j < (int)sizeof sk_signature) bexpect(b, sk_signature[j]);
  }
  bcyc(b, SK_VER_CYC); sk_ext(b); sk_ext(b);
  b->block = BLK_BODY;
  bw(b, SK_REG_SEL, 0x00, 6);
  for (int i = 0; i < SK_CFG_SIZE; i++) {
    btag(b, (uint8_t)i, 0, 1); br(b, SK_REG_DATA, 4);
  }
  sk_exit(b, 0);
}

/* FPGASID blocks */

static void fs_leave(Builder *b)
{
  bw(b, FS_REG_LO, 0x00, 6); bw(b, FS_REG_HI, 0x00, 6);
}

static void fs_exit(Builder *b)
{
  b->block = BLK_EXIT;
  fs_leave(b);
}

/** Diag mode, identifier check and the FPGA revision */
static void fs_probe_head(Builder *b)
{
  bw(b, FS_REG_LO, 0xEE, 6); bw(b, FS_REG_HI, 0xAB, 6);
  btag(b, 0x00, 0, 1); br(b, 0x00, 4); bexpect(b, 0x1D);
  btag(b, 0x01, 0, 1); br(b, 0x01, 4); bexpect(b, 0xF5);
  btag(b, 0x03, 0, 1); br(b, 0x03, 4);
}

/** Probe, leave, then open the config mode of SID 1 or 2 */
static void fs_enter(Builder *b, int sid)
{
  fs_probe_head(b);
  fs_leave(b);
  bw(b, FS_REG_LO, (sid == 2) ? 0x82 : 0x80, 6); bw(b, FS_REG_HI, 0x65, 6);
}

int cfg_clone_fs_check_rev(const CloneSetPair *types, size_t n_type, const CloneSetPair *raws, size_t n_raw,
                           int rev, char *err, size_t cap)
{
  if (rev >= FS_SWAP_MIN_REV) return 0;
  for (size_t i = 0; i < n_type; i++) {
    if (cfg_clone_key_type_sid(types[i].key) == 2) {
      seterr(err, cap, "key '%s' needs FPGA revision %d or higher, this chip has revision %d",
             types[i].key->name, FS_SWAP_MIN_REV, rev);
      return -1;
    }
  }
  for (size_t i = 0; i < n_raw; i++) {
    const CloneKey *k = raws[i].key;
    if (cfg_clone_fs_key_sids(k) == 2) {
      seterr(err, cap, "key '%s' needs FPGA revision %d or higher, this chip has revision %d",
             k->name, FS_SWAP_MIN_REV, rev);
      return -1;
    }
    if (k->access == CLONE_ACC_FS_LEDS && (raws[i].value & 2)) {
      seterr(err, cap, "leds value %d sets the SID 2 bit, FPGA revision %d has no SID 2 LED control",
             (int)raws[i].value, rev);
      return -1;
    }
  }
  return 0;
}

int cfg_clone_fs_key_sids(const CloneKey *key)
{
  switch (key->access) {
    case CLONE_ACC_FS_TYPE: case CLONE_ACC_FS_1C: case CLONE_ACC_FS_1D:
    case CLONE_ACC_FS_1E: case CLONE_ACC_FS_1F:
      return (key->reg == 2) ? 2 : 1;
    case CLONE_ACC_FS_LEDS:
      return 3;
    default:
      return 0;
  }
}

/* BackSID blocks */

static void bs_read(Builder *b, uint8_t idx, uint8_t tag)
{
  bw(b, BS_REG_SEL, idx, 6); bms(b, BS_WAIT_MS);
  btag(b, tag, 0, 1); br(b, BS_REG_RD, 6);
}

/* Read plans */

void cfg_clone_plan_view(const CloneChipPlan *plan, CloneBusPlan *out)
{
  out->enter = plan->enter; out->n_enter = plan->n_enter;
  out->body = plan->body; out->n_body = plan->n_body;
  out->exit = plan->exit; out->n_exit = plan->n_exit;
}

int cfg_clone_build_read(uint8_t chip, const CloneKey * const *keys, size_t count,
                         CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b;
  int need_a = 0, need_b = 0, need_c = 0;  /* PD: type fw, ARM: F H V */
  uint8_t need_mem[ARM_N_MEM] = {0};
  uint8_t offs[0x40] = {0};
  uint8_t bs_idx[0x46] = {0};
  int bs_filter = 0;
  if (plan == NULL || (count > 0 && keys == NULL)) return -1;
  if (!cfg_clone_chip_supported(chip)) {
    seterr(err, cap, "no keys implemented for this chip");
    return -1;
  }
  if (count == 0) {
    seterr(err, cap, "no keys to read");
    return -1;
  }
  if (chip == CHIP_FPGASID) {
    seterr(err, cap, "FPGASID is read with the probe and per SID session builders");
    return -1;
  }
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = keys[i];
    if (k == NULL || k->chip != chip) {
      seterr(err, cap, "key '%s' does not belong to this chip", k ? k->name : "?");
      return -1;
    }
    switch (k->access) {
      case CLONE_ACC_PD_TYPE: case CLONE_ACC_ARM_TYPE: need_a = 1; break;
      case CLONE_ACC_PD_FW: case CLONE_ACC_ARM_FILTER: need_b = 1; break;
      case CLONE_ACC_ARM_FW: need_c = 1; break;
      case CLONE_ACC_ARM_MEM: need_mem[(k->reg / 2) % ARM_N_MEM] = 1; break;
      case CLONE_ACC_SE_MODEL: offs[0x00] = 1; break;
      case CLONE_ACC_SE_REG:
        offs[k->reg] = 1;
        if (k->flags & CLONE_KEYF_WIDE) offs[k->reg + 1] = 1;
        break;
      case CLONE_ACC_BS_TYPE: bs_filter = 1; break;
      case CLONE_ACC_BS_INFO:
        if (k->kind == CLONE_KEY_VERSION3) bs_idx[0x40] = bs_idx[0x41] = bs_idx[0x42] = 1;
        else bs_idx[k->reg] = 1;
        break;
      default: break;
    }
  }
  binit(&b, plan, chip);
  if (chip == CHIP_PDSID) {
    pd_enter(&b);
    b.block = BLK_BODY;
    if (need_a) { btag(&b, RAW_PD_TYPE, 0, 2); br(&b, 0x1F, 6); br(&b, 0x1F, 6); }
    if (need_b) { btag(&b, RAW_PD_FW, 0, 1); br(&b, 0x1D, 6); }
    pd_exit(&b);
  } else if (chip == CHIP_ARMSID || chip == CHIP_ARM2SID) {
    arm_id(&b);
    b.block = BLK_BODY;
    if (need_a) {
      arm_q(&b, ARM_Q_TYPE, ARM_W_QUERY);
      btag(&b, RAW_ARM_F, 0, 1); br(&b, 0x1B, 4);
    }
    if (need_b) {
      arm_q(&b, ARM_Q_FILTER, ARM_W_FILTER);
      btag(&b, RAW_ARM_H_P, 0, 1); br(&b, 0x1B, 4);
      btag(&b, RAW_ARM_H_Q, 0, 1); br(&b, 0x1C, 4);
    }
    if (need_c) {
      arm_q(&b, ARM_Q_VERSION, ARM_W_QUERY);
      btag(&b, RAW_ARM_V_MAJ, 0, 1); br(&b, 0x1B, 4);
      btag(&b, RAW_ARM_V_MIN, 0, 1); br(&b, 0x1C, 4);
    }
    /* Send the memory map queries last: under 'M', $1f takes query arguments only */
    for (int i = 0; i < ARM_N_MEM; i++) {
      if (!need_mem[i]) continue;
      arm_mem_q(&b, arm_mem_queries[i], ARM_W_MEM);
      btag(&b, (uint8_t)(RAW_ARM_MEM + 2 * i), 0, 1); br(&b, 0x1B, 4);
      btag(&b, (uint8_t)(RAW_ARM_MEM + 2 * i + 1), 0, 1); br(&b, 0x1C, 4);
      if (i == 1 || i == 2) bms(&b, ARM_W_MEM_GAP);
    }
    arm_exit(&b);
  } else if (chip == CHIP_SKPICO) {
    sk_read_session(&b);
  } else if (chip == CHIP_BACKSID) {
    /* No config mode is opened, no exit block */
    b.block = BLK_BODY;
    if (bs_filter) {
      for (int i = 0; i < BS_TRIES; i++) bs_read(&b, BS_FILTER, (uint8_t)(CLONE_TAG_BS_TRY + i));
    }
    for (unsigned idx = 0; idx < sizeof bs_idx; idx++) {
      if (bs_idx[idx]) bs_read(&b, (uint8_t)idx, (uint8_t)idx);
    }
  } else {
    se_enter(&b);
    b.block = BLK_BODY;
    for (unsigned off = 0; off < sizeof offs; off++) {
      if (offs[off]) se_rd(&b, (uint8_t)off, -1, 0);
    }
    se_exit(&b);
  }
  if (b.overflow) {
    seterr(err, cap, "plan does not fit");
    return -1;
  }
  return 0;
}

/* FPGASID plans */

int cfg_clone_fs_build_probe(const CloneKey * const *keys, size_t count, CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b;
  uint8_t diag[0x20] = {0};
  if (plan == NULL || (count > 0 && keys == NULL)) return -1;
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = keys[i];
    if (k == NULL || k->chip != CHIP_FPGASID) {
      seterr(err, cap, "key '%s' does not belong to this chip", k ? k->name : "?");
      return -1;
    }
    if (k->access == CLONE_ACC_FS_DIAG) {
      for (unsigned j = 0; j < k->shift && k->reg + j < sizeof diag; j++) diag[k->reg + j] = 1;
    }
  }
  binit(&b, plan, CHIP_FPGASID);
  fs_probe_head(&b);
  b.block = BLK_BODY;
  for (unsigned reg = 0; reg < sizeof diag; reg++) {
    if (diag[reg] && reg != 0x00 && reg != 0x01 && reg != 0x03) {
      btag(&b, (uint8_t)reg, 0, 1); br(&b, (uint8_t)reg, 4);
    }
  }
  fs_exit(&b);
  if (b.overflow) {
    seterr(err, cap, "plan does not fit");
    return -1;
  }
  return 0;
}

int cfg_clone_fs_build_read(int sid, const CloneKey * const *keys, size_t count, CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b;
  uint8_t need[0x20] = {0};
  if (plan == NULL || (count > 0 && keys == NULL) || sid < 1 || sid > 2) return -1;
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = keys[i];
    if (k == NULL || k->chip != CHIP_FPGASID) {
      seterr(err, cap, "key '%s' does not belong to this chip", k ? k->name : "?");
      return -1;
    }
    if (!(cfg_clone_fs_key_sids(k) & (1 << (sid - 1)))) continue;
    switch (k->access) {
      case CLONE_ACC_FS_TYPE: case CLONE_ACC_FS_1F: need[FS_REG_MODE] = 1; break;
      case CLONE_ACC_FS_1E: case CLONE_ACC_FS_LEDS: need[FS_REG_STEREO] = 1; break;
      case CLONE_ACC_FS_1C: need[FS_REG_BIAS] = 1; break;
      default: break;  /* $1d has no readback */
    }
  }
  if (!need[FS_REG_MODE] && !need[FS_REG_STEREO] && !need[FS_REG_BIAS]) {
    seterr(err, cap, "no register to read for SID %d", sid);
    return -1;
  }
  binit(&b, plan, CHIP_FPGASID);
  fs_enter(&b, sid);
  b.block = BLK_BODY;
  for (unsigned reg = FS_REG_BIAS; reg <= FS_REG_MODE; reg++) {
    if (need[reg]) { btag(&b, (uint8_t)fs_tag(sid, reg), 0, 1); br(&b, (uint8_t)reg, 4); }
  }
  fs_exit(&b);
  if (b.overflow) {
    seterr(err, cap, "plan does not fit");
    return -1;
  }
  return 0;
}

int cfg_clone_fs_build_write(int sid, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                             CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b;
  int t1e = 0, t1f = 0, t1c = 0, t1d = 0;
  uint8_t o1e = 0, o1f = 0, n1e = 0, n1f = 0, n1c = 0, n1d = 0;
  if (plan == NULL || old_raw == NULL || (count > 0 && pairs == NULL) || sid < 1 || sid > 2) return -1;
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = pairs[i].key;
    int32_t v = pairs[i].value;
    if (k == NULL || k->chip != CHIP_FPGASID || (k->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE))) {
      seterr(err, cap, "key '%s' cannot be written with raw bus access", k ? k->name : "?");
      return -1;
    }
    if (v < k->min || v > k->max) {
      seterr(err, cap, "key '%s': value outside %d..%d", k->name, (int)k->min, (int)k->max);
      return -1;
    }
    if (!(cfg_clone_fs_key_sids(k) & (1 << (sid - 1)))) continue;
    switch (k->access) {
      case CLONE_ACC_FS_1F:
        if (!old_raw->have[fs_tag(sid, FS_REG_MODE)]) {
          seterr(err, cap, "the current $1f of SID %d was not read", sid);
          return -1;
        }
        if (!t1f) { t1f = 1; o1f = n1f = old_raw->val[fs_tag(sid, FS_REG_MODE)]; }
        n1f = (uint8_t)((n1f & ~k->mask) | (((unsigned)v << k->shift) & k->mask));
        break;
      case CLONE_ACC_FS_1E:
      case CLONE_ACC_FS_LEDS:
        if (!old_raw->have[fs_tag(sid, FS_REG_STEREO)]) {
          seterr(err, cap, "the current $1e of SID %d was not read", sid);
          return -1;
        }
        if (!t1e) { t1e = 1; o1e = n1e = old_raw->val[fs_tag(sid, FS_REG_STEREO)]; }
        if (k->access == CLONE_ACC_FS_LEDS) {
          n1e = (uint8_t)((n1e & 0x7F) | ((((unsigned)v >> (sid - 1)) & 1) << 7));
        } else {
          n1e = (uint8_t)((n1e & ~k->mask) | (((unsigned)v << k->shift) & k->mask));
        }
        break;
      case CLONE_ACC_FS_1C:
        t1c = 1;
        n1c = (uint8_t)((unsigned)v & 0x0F);
        break;
      case CLONE_ACC_FS_1D:
        t1d = 1;
        n1d = (uint8_t)((unsigned)v & 0xFF);
        break;
      default:
        seterr(err, cap, "key '%s' cannot be written with raw bus access", k->name);
        return -1;
    }
  }
  if (!t1e && !t1f && !t1c && !t1d) {
    seterr(err, cap, "no key to write for SID %d", sid);
    return -1;
  }
  if (t1e && (n1e & 7) != (o1e & 7)) {
    seterr(err, cap, "the new $1e $%02X would change the stereo mode bits of $%02X, nothing written", n1e, o1e);
    return -1;
  }
  if (t1f && (n1f & 1) != (o1f & 1)) {
    seterr(err, cap, "the new $1f $%02X would change the filter type bit of $%02X, nothing written", n1f, o1f);
    return -1;
  }
  binit(&b, plan, CHIP_FPGASID);
  fs_enter(&b, sid);
  b.block = BLK_BODY;
  if (t1e) { br(&b, FS_REG_STEREO, 4); bexpect(&b, o1e); }
  if (t1f) { br(&b, FS_REG_MODE, 4); bexpect(&b, o1f); }
  if (t1e) bw(&b, FS_REG_STEREO, n1e, 6);
  if (t1f) bw(&b, FS_REG_MODE, n1f, 6);
  if (t1c) bw(&b, FS_REG_BIAS, n1c, 6);
  if (t1d) bw(&b, FS_REG_DIGIFIX, n1d, 6);
  if (t1e) { btag(&b, (uint8_t)fs_tag(sid, FS_REG_STEREO), 1, 1); br(&b, FS_REG_STEREO, 4); }
  if (t1f) { btag(&b, (uint8_t)fs_tag(sid, FS_REG_MODE), 1, 1); br(&b, FS_REG_MODE, 4); }
  if (t1c) { btag(&b, (uint8_t)fs_tag(sid, FS_REG_BIAS), 1, 1); br(&b, FS_REG_BIAS, 4); }
  fs_exit(&b);
  if (b.overflow) {
    seterr(err, cap, "plan does not fit");
    return -1;
  }
  return 0;
}

uint8_t cfg_clone_custom_flags_off(int custom)
{
  return (custom >= 1 && custom <= 3) ? (uint8_t)(custom * 0x10) : 0;
}

int cfg_clone_build_custom_flags(int custom, CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b;
  uint8_t off = cfg_clone_custom_flags_off(custom);
  if (plan == NULL || off == 0) {
    seterr(err, cap, "custom model must be 1 to 3");
    return -1;
  }
  binit(&b, plan, CHIP_SIDEMU);
  se_enter(&b);
  b.block = BLK_BODY;
  se_rd(&b, off, -1, 0);
  se_exit(&b);
  if (b.overflow) {
    seterr(err, cap, "plan does not fit");
    return -1;
  }
  return 0;
}

/* Write plans */

static int build_write_arm(Builder *b, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                           char *err, size_t cap)
{
  int vals[ARM_N_ITEMS];
  uint8_t p, q;
  if (!old_raw->have[RAW_ARM_H_P] || !old_raw->have[RAW_ARM_H_Q]) {
    seterr(err, cap, "the current filter bytes were not read");
    return -1;
  }
  p = old_raw->val[RAW_ARM_H_P];
  q = old_raw->val[RAW_ARM_H_Q];
  /* An item outside its range stays -1 until a requested value replaces it */
  for (int i = 0; i < ARM_N_ITEMS; i++) vals[i] = cfg_clone_arm_decode(i, p, q);
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = pairs[i].key;
    if (k == NULL || k->chip != b->p->chip || k->access != CLONE_ACC_ARM_FILTER || (k->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE))) {
      seterr(err, cap, "key '%s' cannot be written with raw bus access", k ? k->name : "?");
      return -1;
    }
    if (pairs[i].value < k->min || pairs[i].value > k->max) {
      seterr(err, cap, "key '%s': value outside %d..%d", k->name, (int)k->min, (int)k->max);
      return -1;
    }
    vals[k->reg] = pairs[i].value;
  }
  for (int i = 0; i < ARM_N_ITEMS; i++) {
    if (vals[i] >= 0) continue;
    seterr(err, cap, "the filter state of the chip is not understood (item %d, bytes $%02X $%02X), nothing written", i, p, q);
    return -1;
  }
  arm_id(b);
  b->block = BLK_BODY;
  arm_q(b, ARM_Q_FILTER, ARM_W_FILTER);
  br(b, 0x1B, 4); bexpect(b, p);
  br(b, 0x1C, 4); bexpect(b, q);
  for (int i = 0; i < ARM_N_ITEMS; i++) arm_cmd(b, cfg_clone_arm_encode(i, vals[i]), ARM_W_FILTER);
  arm_cmd(b, ARM_SAVE_RAM, ARM_W_FILTER);
  arm_q(b, ARM_Q_FILTER, ARM_W_FILTER);
  btag(b, RAW_ARM_H_P, 1, 1); br(b, 0x1B, 4);
  btag(b, RAW_ARM_H_Q, 1, 1); br(b, 0x1C, 4);
  arm_exit(b);
  return 0;
}

static int build_write_sidemu(Builder *b, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                              char *err, size_t cap)
{
  uint8_t newv[0x40];
  uint8_t touched[0x40] = {0};
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = pairs[i].key;
    if (k == NULL || k->chip != CHIP_SIDEMU || k->access != CLONE_ACC_SE_REG ||
        (k->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE | CLONE_KEYF_WIDE))) {
      seterr(err, cap, "key '%s' cannot be written with raw bus access", k ? k->name : "?");
      return -1;
    }
    if (!cfg_clone_sidemu_write_off_ok(k->reg)) {
      seterr(err, cap, "key '%s': offset $%02X is outside the write whitelist", k->name, k->reg);
      return -1;
    }
    if (pairs[i].value < k->min || pairs[i].value > k->max) {
      seterr(err, cap, "key '%s': value outside %d..%d", k->name, (int)k->min, (int)k->max);
      return -1;
    }
    if (!old_raw->have[k->reg]) {
      seterr(err, cap, "the current byte of offset $%02X was not read", k->reg);
      return -1;
    }
    if (!touched[k->reg]) {
      touched[k->reg] = 1;
      newv[k->reg] = old_raw->val[k->reg];
    }
    newv[k->reg] = (uint8_t)((newv[k->reg] & ~k->mask) | (((unsigned)pairs[i].value << k->shift) & k->mask));
  }
  for (unsigned off = 0; off < sizeof touched; off++) {
    if (touched[off] && !cfg_clone_sidemu_byte_ok((uint8_t)off, old_raw->val[off], newv[off])) {
      seterr(err, cap, "the new byte $%02X for offset $%02X would change protected bits of $%02X", newv[off], off, old_raw->val[off]);
      return -1;
    }
  }
  se_enter(b);
  b->block = BLK_BODY;
  for (unsigned off = 0; off < sizeof touched; off++) {
    if (!touched[off]) continue;
    se_rd(b, (uint8_t)off, old_raw->val[off], -1);
    se_wr(b, (uint8_t)off, newv[off]);
    se_rd(b, (uint8_t)off, -1, 1);
  }
  se_exit(b);
  return 0;
}

static int build_write_skpico(Builder *b, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                              char *err, size_t cap)
{
  uint8_t cfg[SK_CFG_SIZE];
  int u64 = old_raw->u64fw != 0;
  for (int i = 0; i < SK_CFG_SIZE; i++) {
    if (!old_raw->have[i]) {
      seterr(err, cap, "profile byte %d was not read", i);
      return -1;
    }
    cfg[i] = old_raw->val[i];
    if (cfg[i] >= SK_EXTEND) {
      seterr(err, cap, "profile byte %d holds $%02X: a byte of $FA or higher is a chip command, the profile is not written", i, cfg[i]);
      return -1;
    }
  }
  if (cfg[0] > 3 || cfg[8] > (u64 ? 6 : 5)) {
    seterr(err, cap, "profile type bytes $%02X $%02X are outside the range of the firmware line, the profile is not written", cfg[0], cfg[8]);
    return -1;
  }
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = pairs[i].key;
    unsigned idx;
    int profile_type;
    if (k == NULL || k->chip != CHIP_SKPICO) {
      seterr(err, cap, "key '%s' cannot be written with raw bus access", k ? k->name : "?");
      return -1;
    }
    profile_type = sk_profile_type(&pairs[i], u64);  /* Sole profile type value */
    if (!profile_type && (k->access != CLONE_ACC_SK_CFG || (k->flags & (CLONE_KEYF_RO | CLONE_KEYF_TYPE)))) {
      seterr(err, cap, "key '%s' cannot be written with raw bus access", k->name);
      return -1;
    }
    if (cfg_clone_pair_line_check(&pairs[i], u64, err, cap) != 0) return -1;
    if (!profile_type && (pairs[i].value < k->min || pairs[i].value > k->max)) {
      seterr(err, cap, "key '%s': value outside %d..%d", k->name, (int)k->min, (int)k->max);
      return -1;
    }
    idx = (u64 && k->mask != 0) ? k->mask : k->reg;
    cfg[idx] = (uint8_t)pairs[i].value;
  }
  bw(b, SK_REG_MODE, SK_ENTER, 6); sk_ext(b); bw(b, SK_REG_SEL, 0x00, 6);
  b->block = BLK_BODY;
  for (int i = 0; i < SK_CFG_SIZE; i++) bw(b, SK_REG_DATA, cfg[i], 6);
  bw(b, SK_REG_DATA, SK_APPLY, 6);
  sk_exit(b, 1);
  return 0;
}

int cfg_clone_build_write(uint8_t chip, const CloneSetPair *pairs, size_t count, const CloneRaw *old_raw,
                          CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b;
  int rc;
  if (plan == NULL || old_raw == NULL || (count > 0 && pairs == NULL)) return -1;
  if (count == 0) {
    seterr(err, cap, "no keys to write");
    return -1;
  }
  binit(&b, plan, chip);
  if (chip == CHIP_ARMSID || chip == CHIP_ARM2SID) {
    rc = build_write_arm(&b, pairs, count, old_raw, err, cap);
  } else if (chip == CHIP_SIDEMU) {
    rc = build_write_sidemu(&b, pairs, count, old_raw, err, cap);
  } else if (chip == CHIP_SKPICO) {
    rc = build_write_skpico(&b, pairs, count, old_raw, err, cap);
  } else if (chip == CHIP_FPGASID) {
    seterr(err, cap, "FPGASID is written with the per SID session builder");
    rc = -1;
  } else {
    seterr(err, cap, "this chip has no key that is written with raw bus access");
    rc = -1;
  }
  if (rc == 0 && b.overflow) {
    seterr(err, cap, "plan does not fit");
    rc = -1;
  }
  return rc;
}

int cfg_clone_plan_raw(const CloneChipPlan *plan, int phase, const uint8_t *reads, size_t n_reads,
                       CloneRaw *raw, char *err, size_t cap)
{
  if (raw == NULL) return -1;
  memset(raw, 0, sizeof *raw);
  return cfg_clone_plan_raw_add(plan, phase, reads, n_reads, raw, err, cap);
}

/** Apply SKPico identity rules to version bytes of an image */
static int sk_check_version(CloneRaw *raw, char *err, size_t cap)
{
  static const uint8_t sig[6] = { 0x53, 0x4B, 0x70, 0x69, 0x63, 0x6F };
  if (!raw->have[CLONE_TAG_SK_VER + 11]) return 0;
  for (int j = 2; j <= 5; j++) raw->val[CLONE_TAG_SK_VER + j] |= 0x60;
  for (int j = 0; j < 6; j++) {
    if (raw->val[CLONE_TAG_SK_VER + j] != sig[j]) {
      seterr(err, cap, "identity check failed: the version string does not start with SKpico");
      return -1;
    }
  }
  raw->u64fw = (raw->val[CLONE_TAG_SK_VER + 11] == SK_U64_MARK) ? 1 : 0;
  return 0;
}

int cfg_clone_plan_raw_add(const CloneChipPlan *plan, int phase, const uint8_t *reads, size_t n_reads,
                           CloneRaw *raw, char *err, size_t cap)
{
  if (plan == NULL || raw == NULL) return -1;
  for (size_t i = 0; i < plan->n_tags; i++) {
    const CloneTag *t = &plan->tags[i];
    if (t->phase != phase) continue;
    if ((size_t)t->idx + t->count > n_reads || reads == NULL) {
      seterr(err, cap, "the read of register tag $%02X is missing", t->tag);
      return -1;
    }
    if (t->count == 2 && ((reads[t->idx] & 1) != (reads[t->idx + 1] & 1))) {
      seterr(err, cap, "unstable read of the type byte ($%02X then $%02X)", reads[t->idx], reads[t->idx + 1]);
      return -1;
    }
    raw->val[t->tag] = reads[t->idx];
    raw->have[t->tag] = 1;
  }
  if (plan->chip == CHIP_SKPICO && phase == 0) return sk_check_version(raw, err, cap);
  return 0;
}

int cfg_clone_verify_raw(const CloneRaw *raw, const CloneSetPair *pairs, size_t count,
                         int *result, int32_t *actual, char *err, size_t cap)
{
  for (size_t i = 0; i < count; i++) {
    int32_t v = -1;
    if (pairs[i].key->flags & CLONE_KEYF_WRITEONLY) {
      result[i] = CLONE_VERIFY_UNVERIFIED;
      actual[i] = -1;
      continue;
    }
    if (cfg_clone_key_decode(pairs[i].key, raw, &v) != 0) {
      seterr(err, cap, "the verify read of key '%s' is missing", pairs[i].key->name);
      return -1;
    }
    actual[i] = v;
    result[i] = (v == pairs[i].value) ? CLONE_VERIFY_OK : CLONE_VERIFY_MISMATCH;
  }
  return 0;
}

int cfg_clone_verify_write(const CloneChipPlan *plan, const CloneSetPair *pairs, size_t count,
                           const uint8_t *reads, size_t n_reads, int *result, int32_t *actual,
                           char *err, size_t cap)
{
  CloneRaw raw;
  if (cfg_clone_plan_raw(plan, 1, reads, n_reads, &raw, err, cap) != 0) return -1;
  return cfg_clone_verify_raw(&raw, pairs, count, result, actual, err, cap);
}

int cfg_clone_te_build_write(const CloneSetPair *pairs, size_t count, CloneChipPlan *plan, char *err, size_t cap)
{
  Builder b = { plan, BLK_BODY, 0 };
  int filter = -1, waves = -1;
  if (plan == NULL || (pairs == NULL && count > 0)) return -1;
  memset(plan, 0, sizeof *plan);
  plan->chip = CHIP_TESID;
  for (size_t i = 0; i < count; i++) {
    const CloneKey *k = pairs[i].key;
    if (k->chip != CHIP_TESID || (k->access != CLONE_ACC_TE_FILTER && k->access != CLONE_ACC_TE_WAVE)) {
      seterr(err, cap, "key '%s' has no TESID bus write", k->name);
      return -1;
    }
    if (k->access == CLONE_ACC_TE_FILTER) {
      filter = pairs[i].value & k->mask;
    } else {
      if (waves < 0) waves = 0;
      if (pairs[i].value) waves |= k->mask;
    }
  }
  if (filter >= 0) bw(&b, TE_REG_FILTER, (uint8_t)(TE_FILTER_CMD | filter), TE_CMD_CYCLES);
  if (waves >= 0) {
    bw(&b, TE_REG_KEY1, 'T', TE_CMD_CYCLES);
    bw(&b, TE_REG_KEY2, 'Q', TE_CMD_CYCLES);
    bw(&b, TE_REG_WAVE, (uint8_t)(TE_WAVE_CMD | waves), TE_CMD_CYCLES);
  }
  return 0;
}

/* Whitelist */

static const CloneStep pd_exit_steps[] = { CLONE_W(0x1D, 0x00, 6) };
static const CloneStep se_exit_steps[] = {
  CLONE_W(0x1E, 0x42, 6), CLONE_CYC(SE_WAIT), CLONE_W(0x1E, 0x60, 6), CLONE_CYC(SE_WAIT)
};

static int steps_equal(const CloneStep *a, size_t na, const CloneStep *b, size_t nb)
{
  if (na != nb) return 0;
  for (size_t i = 0; i < na; i++) {
    if (a[i].type != b[i].type || a[i].off != b[i].off || a[i].val != b[i].val || a[i].n != b[i].n) return 0;
  }
  return 1;
}

typedef struct Guard {
  int sel;       /* SIDEmu: last value written to the select register, -1 none */
  int last_arg;  /* ARM: last value written to $1f, -1 none */
  int last_cmd;  /* ARM: last value written to $1e, -1 none */
} Guard;

static int check_write_pd(const CloneStep *s, char *err, size_t cap)
{
  if (s->off == 0x1D && (s->val == 0x50 || s->val == 0x00)) return 0;
  if (s->off == 0x1E && s->val == 0x44) return 0;
  if (s->off == 0x1F) seterr(err, cap, "refused: the PDSID type is set through CLONE_SET_SIDTYPE, not with a bus write");
  else seterr(err, cap, "refused: PDSID write $%02X=$%02X is outside the whitelist", s->off, s->val);
  return -1;
}

/** Return 1 for an argument of an ARM2SID memory map query, every other one is a memory map write */
static int arm_is_mem_query(int arg)
{
  for (int i = 0; i < ARM_N_MEM; i++) {
    if (arg == arm_mem_queries[i]) return 1;
  }
  return 0;
}

/**
 * @brief: Check one ARM write. Check every $1e command against the last $1f
 * argument, and $1f while $1e holds a memory map command, to cover both
 * write orders.
 *
 */
static int check_write_arm(uint8_t chip, const CloneStep *s, Guard *g, char *err, size_t cap)
{
  if (s->off == 0x1D && (s->val == 0x53 || s->val == 0x00)) return 0;
  if (s->off == 0x1E && s->val == ARM_CMD_I) {
    if (g->last_arg < 0 || g->last_arg == ARM_Q_TYPE || g->last_arg == ARM_Q_FILTER || g->last_arg == ARM_Q_VERSION) {
      g->last_cmd = s->val;
      return 0;
    }
    seterr(err, cap, "refused: ARM command 'I' with argument $%02X is outside the whitelist", g->last_arg);
    return -1;
  }
  if (s->off == 0x1E && s->val == ARM_CMD_E) {
    if (g->last_arg == ARM_SAVE_RAM || (g->last_arg >= 0x80 && g->last_arg <= 0xBF)) {
      g->last_cmd = s->val;
      return 0;
    }
    seterr(err, cap, "refused: ARM command 'E' with argument $%02X (type, flash save and others are not sent)", g->last_arg < 0 ? 0 : g->last_arg);
    return -1;
  }
  if (s->off == 0x1E && s->val == ARM_CMD_M && chip == CHIP_ARM2SID) {
    if (arm_is_mem_query(g->last_arg)) {
      g->last_cmd = s->val;
      return 0;
    }
    seterr(err, cap, "refused: ARM2SID command 'M' with argument $%02X (memory map writes are not sent)", g->last_arg < 0 ? 0 : g->last_arg);
    return -1;
  }
  if (s->off == 0x1F) {
    int ok = s->val == 0x44 || s->val == ARM_Q_TYPE || s->val == ARM_Q_FILTER || s->val == ARM_Q_VERSION ||
             (s->val >= 0x80 && s->val <= 0xBF) || s->val == ARM_SAVE_RAM ||
             (chip == CHIP_ARM2SID && arm_is_mem_query(s->val));
    if (g->last_cmd == ARM_CMD_M && !arm_is_mem_query(s->val)) {
      seterr(err, cap, "refused: ARM2SID argument $%02X while the memory map command is selected", s->val);
      return -1;
    }
    if (ok) {
      g->last_arg = s->val;
      return 0;
    }
    seterr(err, cap, "refused: ARM argument $%02X is outside the whitelist", s->val);
    return -1;
  }
  seterr(err, cap, "refused: ARM write $%02X=$%02X is outside the whitelist", s->off, s->val);
  return -1;
}

static int check_write_sidemu(const CloneStep *s, Guard *g, char *err, size_t cap)
{
  if (s->off == SE_REG_SEL) {
    int ok = s->val == 0x42 || s->val == 0x45 || s->val == 0x60 || s->val == SE_OFF_ID ||
             s->val <= 0x08 || s->val == 0x10 || s->val == 0x20 || s->val == 0x30;
    if (!ok) {
      seterr(err, cap, "refused: SIDEmu offset $%02X is outside the whitelist", s->val);
      return -1;
    }
    g->sel = s->val;
    return 0;
  }
  if (s->off == SE_REG_DATA) {
    if (g->sel >= 0 && cfg_clone_sidemu_write_off_ok((uint8_t)g->sel) && g->sel <= 0x08) return 0;
    if (g->sel == SE_OFF_ID && s->val == 0x00) return 0;
    seterr(err, cap, "refused: SIDEmu data write $%02X at offset $%02X", s->val, g->sel < 0 ? 0 : g->sel);
    return -1;
  }
  seterr(err, cap, "refused: SIDEmu write $%02X=$%02X is outside the whitelist", s->off, s->val);
  return -1;
}

/* SKPico, FPGASID and BackSID whitelists */

static int check_plan_skpico(const CloneBusPlan *plan, char *err, size_t cap)
{
  static const CloneStep leave[] = { CLONE_W(SK_REG_MODE, SK_LEAVE, 6) };
  static const CloneStep leave_ms[] = { CLONE_W(SK_REG_MODE, SK_LEAVE, 6), CLONE_MS(SK_APPLY_MS) };
  const CloneStep *blocks[3] = { plan->enter, plan->body, plan->exit };
  size_t counts[3] = { plan->n_enter, plan->n_body, plan->n_exit };
  int selected = 0, applied = 0;
  unsigned data = 0;
  if (!steps_equal(plan->exit, plan->n_exit, leave, ARRAY_LEN(leave)) &&
      !steps_equal(plan->exit, plan->n_exit, leave_ms, ARRAY_LEN(leave_ms))) {
    seterr(err, cap, "refused: the plan has no exit block");
    return -1;
  }
  for (int bl = 0; bl < 3; bl++) {
    for (size_t i = 0; i < counts[bl]; i++) {
      const CloneStep *s = &blocks[bl][i];
      if (s->type != CLONE_STEP_W) continue;
      if (s->off == SK_REG_MODE) {
        if (s->val == SK_ENTER && bl == 0) continue;
        if (s->val == SK_LEAVE && bl == 2) continue;
        if (s->val == 0xFB) seterr(err, cap, "refused: SKPico $1f = $FB is never written");
        else seterr(err, cap, "refused: SKPico mode write $%02X is outside the whitelist", s->val);
        return -1;
      }
      if (s->off == SK_REG_SEL) {
        if (!selected && s->val == 0x00) { selected = 1; continue; }
        if (!selected && s->val >= 0xE0) continue;
        seterr(err, cap, "refused: SKPico select write $%02X is outside the whitelist", s->val);
        return -1;
      }
      if (s->off == SK_REG_DATA) {
        if (!selected) {
          if (s->val == SK_EXTEND) continue;
          seterr(err, cap, "refused: SKPico data write $%02X before the profile select", s->val);
          return -1;
        }
        if (applied) {
          seterr(err, cap, "refused: SKPico data write after the apply");
          return -1;
        }
        if (s->val < SK_EXTEND) {
          if (++data > SK_CFG_SIZE) {
            seterr(err, cap, "refused: more than %d SKPico profile bytes", SK_CFG_SIZE);
            return -1;
          }
          continue;
        }
        if (s->val == SK_APPLY && data == SK_CFG_SIZE) { applied = 1; continue; }
        if (s->val == SK_APPLY) seterr(err, cap, "refused: SKPico apply after %u of %d profile bytes", data, SK_CFG_SIZE);
        else seterr(err, cap, "refused: SKPico $1d = $%02X is a chip command or a profile byte of $FA or higher", s->val);
        return -1;
      }
      seterr(err, cap, "refused: SKPico write $%02X=$%02X is outside the whitelist", s->off, s->val);
      return -1;
    }
  }
  if (data != 0 && !applied) {
    seterr(err, cap, "refused: the SKPico profile write has no apply");
    return -1;
  }
  return 0;
}

static int check_plan_fpgasid(const CloneBusPlan *plan, char *err, size_t cap)
{
  static const CloneStep leave[] = { CLONE_W(FS_REG_LO, 0x00, 6), CLONE_W(FS_REG_HI, 0x00, 6) };
  const CloneStep *blocks[3] = { plan->enter, plan->body, plan->exit };
  size_t counts[3] = { plan->n_enter, plan->n_body, plan->n_exit };
  int mode = 0, pend = -1, last_off = -1;
  int exp1e = -1, exp1f = -1;
  if (!steps_equal(plan->exit, plan->n_exit, leave, ARRAY_LEN(leave))) {
    seterr(err, cap, "refused: the plan has no exit block");
    return -1;
  }
  for (int bl = 0; bl < 3; bl++) {
    for (size_t i = 0; i < counts[bl]; i++) {
      const CloneStep *s = &blocks[bl][i];
      if (s->type == CLONE_STEP_R) { last_off = s->off; continue; }
      if (s->type == CLONE_STEP_EXPECT) {
        if (last_off == FS_REG_STEREO) exp1e = s->val;
        if (last_off == FS_REG_MODE) exp1f = s->val;
        continue;
      }
      if (s->type != CLONE_STEP_W) continue;
      if (s->off == FS_REG_LO) {
        if (pend >= 0 || !(s->val == 0x00 || s->val == 0xEE || s->val == 0x80 || s->val == 0x82)) {
          if (s->val == 0xA5) seterr(err, cap, "refused: FPGASID flash mode ($19 = $A5) is never entered");
          else seterr(err, cap, "refused: FPGASID $19 = $%02X is outside the whitelist", s->val);
          return -1;
        }
        pend = s->val;
        continue;
      }
      if (s->off == FS_REG_HI) {
        int ok = (pend == 0x00 && s->val == 0x00) || (pend == 0xEE && s->val == 0xAB) ||
                 ((pend == 0x80 || pend == 0x82) && s->val == 0x65);
        if (!ok) {
          if (s->val == 0xF7) seterr(err, cap, "refused: FPGASID flash mode ($1a = $F7) is never entered");
          else seterr(err, cap, "refused: FPGASID cookie $%02X $%02X is outside the whitelist", pend < 0 ? 0 : pend, s->val);
          return -1;
        }
        mode = (pend == 0x00) ? 0 : (pend == 0xEE) ? 1 : 2;
        pend = -1;
        exp1e = exp1f = -1;
        continue;
      }
      if (pend >= 0) {
        seterr(err, cap, "refused: FPGASID write to $%02X between the two cookie bytes", s->off);
        return -1;
      }
      if (mode != 2) {
        seterr(err, cap, "refused: FPGASID write $%02X=$%02X outside the config mode", s->off, s->val);
        return -1;
      }
      if (s->off == FS_REG_BIAS && s->val <= 0x0F) continue;
      if (s->off == FS_REG_DIGIFIX) continue;
      if (s->off == FS_REG_STEREO && exp1e >= 0 && (s->val & 7) == (exp1e & 7)) continue;
      if (s->off == FS_REG_MODE && exp1f >= 0 && (s->val & 1) == (exp1f & 1)) continue;
      if (s->off == FS_REG_STEREO) seterr(err, cap, "refused: FPGASID $1e write $%02X changes the stereo mode bits or has no guard read", s->val);
      else if (s->off == FS_REG_MODE) seterr(err, cap, "refused: FPGASID $1f write $%02X changes the filter type bit or has no guard read (the type goes through CLONE_SET_SIDTYPE)", s->val);
      else seterr(err, cap, "refused: FPGASID write $%02X=$%02X is outside the whitelist", s->off, s->val);
      return -1;
    }
  }
  return 0;
}

static int check_plan_backsid(const CloneBusPlan *plan, char *err, size_t cap)
{
  const CloneStep *blocks[3] = { plan->enter, plan->body, plan->exit };
  size_t counts[3] = { plan->n_enter, plan->n_body, plan->n_exit };
  if (plan->n_exit != 0) {
    seterr(err, cap, "refused: a BackSID plan has no exit block");
    return -1;
  }
  for (int bl = 0; bl < 3; bl++) {
    for (size_t i = 0; i < counts[bl]; i++) {
      const CloneStep *s = &blocks[bl][i];
      if (s->type != CLONE_STEP_W) continue;
      if (s->off == BS_REG_SEL && (s->val == BS_FILTER || s->val == 0x40 || s->val == 0x41 ||
                                   s->val == 0x42 || s->val == 0x45)) continue;
      if (s->off == BS_REG_SEL) seterr(err, cap, "refused: BackSID register index $%02X is outside the read whitelist", s->val);
      else seterr(err, cap, "refused: BackSID write $%02X=$%02X is outside the whitelist (the type goes through CLONE_SET_SIDTYPE)", s->off, s->val);
      return -1;
    }
  }
  return 0;
}

/** TESID: $1c = $e0..$e1 alone, or $1f = 'T', $1e = 'Q', $1d = $c0..$cf in this order, no reads */
static int check_plan_tesid(const CloneBusPlan *plan, char *err, size_t cap)
{
  const CloneStep *blocks[3] = { plan->enter, plan->body, plan->exit };
  size_t counts[3] = { plan->n_enter, plan->n_body, plan->n_exit };
  int seq = 0;
  for (int bl = 0; bl < 3; bl++) {
    for (size_t i = 0; i < counts[bl]; i++) {
      const CloneStep *s = &blocks[bl][i];
      if (s->type == CLONE_STEP_R || s->type == CLONE_STEP_EXPECT) {
        seterr(err, cap, "refused: a TESID plan has no reads");
        return -1;
      }
      if (s->type != CLONE_STEP_W) continue;
      if (seq == 0 && s->off == TE_REG_FILTER && (s->val & 0xFE) == TE_FILTER_CMD) continue;
      if (seq == 0 && s->off == TE_REG_KEY1 && s->val == 'T') { seq = 1; continue; }
      if (seq == 1 && s->off == TE_REG_KEY2 && s->val == 'Q') { seq = 2; continue; }
      if (seq == 2 && s->off == TE_REG_WAVE && (s->val & 0xF0) == TE_WAVE_CMD) { seq = 0; continue; }
      seterr(err, cap, "refused: TESID write $%02X=$%02X is outside the whitelist", s->off, s->val);
      return -1;
    }
  }
  if (seq != 0) {
    seterr(err, cap, "refused: TESID waveform sequence is not complete");
    return -1;
  }
  return 0;
}

int cfg_clone_check_plan(uint8_t chip, const CloneBusPlan *plan, char *err, size_t cap)
{
  const CloneStep *blocks[3];
  size_t counts[3];
  Guard g = { -1, -1, -1 };
  if (plan == NULL) return -1;
  if (!cfg_clone_chip_supported(chip)) {
    seterr(err, cap, "refused: no whitelist for this chip");
    return -1;
  }
  if (chip == CHIP_SKPICO) return check_plan_skpico(plan, err, cap);
  if (chip == CHIP_FPGASID) return check_plan_fpgasid(plan, err, cap);
  if (chip == CHIP_BACKSID) return check_plan_backsid(plan, err, cap);
  if (chip == CHIP_TESID) return check_plan_tesid(plan, err, cap);
  blocks[0] = plan->enter; counts[0] = plan->n_enter;
  blocks[1] = plan->body;  counts[1] = plan->n_body;
  blocks[2] = plan->exit;  counts[2] = plan->n_exit;
  if (chip == CHIP_SIDEMU) {
    if (!steps_equal(plan->exit, plan->n_exit, se_exit_steps, ARRAY_LEN(se_exit_steps))) {
      seterr(err, cap, "refused: the plan has no exit block");
      return -1;
    }
  } else if (!steps_equal(plan->exit, plan->n_exit, pd_exit_steps, ARRAY_LEN(pd_exit_steps))) {
    seterr(err, cap, "refused: the plan has no exit block");
    return -1;
  }
  for (int bl = 0; bl < 3; bl++) {
    for (size_t i = 0; i < counts[bl]; i++) {
      const CloneStep *s = &blocks[bl][i];
      int rc;
      if (s->type != CLONE_STEP_W) continue;
      if (chip == CHIP_PDSID) rc = check_write_pd(s, err, cap);
      else if (chip == CHIP_SIDEMU) rc = check_write_sidemu(s, &g, err, cap);
      else rc = check_write_arm(chip, s, &g, err, cap);
      if (rc != 0) return -1;
    }
  }
  return 0;
}

void cfg_clone_assumed_raw_line(uint8_t chip, int u64fw, CloneRaw *raw)
{
  memset(raw, 0, sizeof *raw);
  memset(raw->have, 1, sizeof raw->have);
  if (chip == CHIP_SIDEMU) {
    raw->val[0x10] = 0x01; raw->val[0x20] = 0x01; raw->val[0x30] = 0x01;
  } else if (chip == CHIP_SKPICO) {
    /* Default profile of the firmware line, version string bytes stay $00 */
    raw->val[0] = 1; raw->val[1] = 12; raw->val[2] = 1; raw->val[3] = 14;
    raw->val[8] = 3; raw->val[9] = 12; raw->val[10] = u64fw ? 14 : 0; raw->val[11] = 14;
    raw->val[12] = 5; raw->val[58] = 7; raw->val[59] = 0; raw->val[60] = u64fw ? 16 : 15; raw->val[61] = 0;
    raw->u64fw = u64fw ? 1 : 0;
  } else if (chip == CHIP_FPGASID) {
    raw->val[0x03] = 7;  /* FPGA revision with the SID 2 swap mode */
  } else if (chip == CHIP_BACKSID) {
    for (int i = 0; i < BS_TRIES; i++) raw->val[CLONE_TAG_BS_TRY + i] = 0;
  }
}

void cfg_clone_assumed_raw(uint8_t chip, CloneRaw *raw)
{
  cfg_clone_assumed_raw_line(chip, 0, raw);
}

/* Type routing */

int cfg_clone_model_is_custom(int32_t value, int *custom)
{
  if (value < 5 || value > 7) return 0;
  if (custom != NULL) *custom = (int)value - 4;
  return 1;
}

int cfg_clone_check_custom_core(int custom, int flags, uint8_t type, const char *source, uint8_t *core,
                                char *err, size_t cap)
{
  uint8_t have;
  if (core != NULL) *core = 0;
  if (flags < 0) {
    seterr(err, cap, "the flags of custom model %d were not read", custom);
    return -1;
  }
  if (!(flags & 0x01)) {
    seterr(err, cap, "custom model %d is disabled in the chip", custom);
    return -1;
  }
  have = (flags & 0x02) ? TYPE_8580 : TYPE_6581;
  if (core != NULL) *core = have;
  if ((type == TYPE_6581 || type == TYPE_8580) && type != have) {
    seterr(err, cap, "custom model %d has the %s core (flags $%02X), %s %s", custom,
           have == TYPE_8580 ? "8580" : "6581", (unsigned)(flags & 0xFF), source,
           type == TYPE_8580 ? "8580" : "6581");
    return -1;
  }
  return 0;
}

int cfg_clone_route_type(const CloneKey *key, int32_t value, int custom_flags,
                         uint8_t *type, uint8_t *variant, char *err, size_t cap)
{
  int custom = 0;
  if (key == NULL || type == NULL || variant == NULL) return -1;
  if (!(key->flags & CLONE_KEYF_TYPE)) {
    seterr(err, cap, "key '%s' does not change the SID type", key->name);
    return -1;
  }
  if (value < key->min || value > key->max) {
    seterr(err, cap, "key '%s': value outside %d..%d", key->name, (int)key->min, (int)key->max);
    return -1;
  }
  if (cfg_clone_value_settable(key, value, err, cap) != 0) return -1;
  if (key->chip == CHIP_SKPICO) {
    *variant = 0;
    if (value == 0) *type = TYPE_6581;
    else if (value == 4) *type = TYPE_FMOPL;
    else {
      *type = TYPE_8580;
      *variant = (value == 2) ? 1 : 0;
    }
    return 0;
  }
  if (key->chip != CHIP_SIDEMU) {
    *type = value == 0 ? TYPE_6581 : TYPE_8580;
    *variant = 0;
    return 0;
  }
  if (cfg_clone_model_is_custom(value, &custom)) {
    if (custom_flags < 0) {
      seterr(err, cap, "the flags of custom model %d were not read", custom);
      return -1;
    }
    if (!(custom_flags & 0x01)) {
      seterr(err, cap, "custom model %d is disabled in the chip", custom);
      return -1;
    }
    *type = (custom_flags & 0x02) ? TYPE_8580 : TYPE_6581;
    *variant = (uint8_t)value;
    return 0;
  }
  if (value == 4) {
    *type = TYPE_8580;
    *variant = 1;
    return 0;
  }
  *type = TYPE_6581;
  *variant = (uint8_t)(value + 1);
  return 0;
}
