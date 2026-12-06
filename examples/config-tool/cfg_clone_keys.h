/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_keys.h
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
 * Settings key table of the clone chips PDsid, ARMSID, ARM2SID, SIDEmu,
 * SKPico, FPGASID and BackSID.
 * Only keys offered by the CLI are listed. A key with CLONE_KEYF_TYPE changes
 * the SID type and is always set through CLONE_SET_SIDTYPE, never with a raw
 * bus write. This table is data only: sequences live in cfg_clone_chips.c.
 * The table is static const, every file that includes this header (directly
 * or through cfg_clone_chips.h) holds its own copy. Use the accessors of
 * cfg_clone_chips.h to read it.
 */

#ifndef _CFG_CLONE_KEYS_H_
#define _CFG_CLONE_KEYS_H_
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "usbsid_protocol.h"

#ifdef __cplusplus
  extern "C" {
#endif

/* Value kinds */
typedef enum CloneKeyKind {
  CLONE_KEY_ENUM = 0,  /* One of names, number is the index in names */
  CLONE_KEY_INT,       /* Number min..max */
  CLONE_KEY_FLAG,      /* off (0) or on (1) */
  CLONE_KEY_HEX,       /* Raw byte or 16 bit word, shown as $xx, read only */
  CLONE_KEY_VERSION,   /* major.minor, value = major * 256 + minor, read only */
  CLONE_KEY_VERSION3,  /* major.minor.patch, value = major << 16 | minor << 8 | patch, read only */
  CLONE_KEY_STRING,    /* Text taken from the raw image, read only */
} CloneKeyKind;

/* Register access: tells plan builders where the value lives */
typedef enum CloneKeyAccess {
  CLONE_ACC_NONE = 0,
  CLONE_ACC_PD_TYPE,     /* PDsid $1f bit 0 */
  CLONE_ACC_PD_FW,       /* PDsid $1d */
  CLONE_ACC_ARM_TYPE,    /* ARM query F, $1b: $36 = 6581, $38 = 8580 */
  CLONE_ACC_ARM_FILTER,  /* ARM query H, item number in reg */
  CLONE_ACC_ARM_FW,      /* ARM query V, major in $1b, minor in $1c */
  CLONE_ACC_ARM_MEM,     /* ARM2SID memory map query, reg = 2 * query (M X L H) + reply byte, mask and shift */
  CLONE_ACC_SE_MODEL,   /* SIDEmu offset $00 bits 2..0 */
  CLONE_ACC_SE_REG,      /* SIDEmu offset reg, mask and shift */
  CLONE_ACC_SK_TYPE,     /* SKPico profile byte reg (0 SID 1, 8 SID 2), whole byte */
  CLONE_ACC_SK_CFG,      /* SKPico profile byte reg, whole byte, mask = index on the U64 line when not 0 */
  CLONE_ACC_SK_VER,      /* SKPico version string of the read session */
  CLONE_ACC_FS_TYPE,     /* FPGASID $1f bit 0 of SID reg (1 or 2), through CLONE_SET_SIDTYPE */
  CLONE_ACC_FS_1C,       /* FPGASID $1c of SID reg, bits 3..0 signed filter bias */
  CLONE_ACC_FS_1D,       /* FPGASID $1d of SID reg, digifix, write only */
  CLONE_ACC_FS_1E,       /* FPGASID $1e of SID reg, mask and shift */
  CLONE_ACC_FS_1F,       /* FPGASID $1f of SID reg, mask and shift */
  CLONE_ACC_FS_LEDS,     /* FPGASID $1e bit 7 of SID 1 (bit 0) and SID 2 (bit 1) */
  CLONE_ACC_FS_DIAG,     /* FPGASID diag registers from reg, shift bytes, mask 1 = little endian */
  CLONE_ACC_BS_TYPE,     /* BackSID filter read (index $03), through CLONE_SET_SIDTYPE */
  CLONE_ACC_BS_INFO,     /* BackSID read only index reg ($40 $41 $42 version, $45 hardware) */
  CLONE_ACC_TE_TYPE,     /* TESID type, through CLONE_SET_SIDTYPE, write only */
  CLONE_ACC_TE_FILTER,   /* TESID $1c = $e0 | mode, write only */
  CLONE_ACC_TE_WAVE,     /* TESID alternate waveform bit (mask) of $1d after 'T' 'Q', write only */
} CloneKeyAccess;

/* Key flags */
#define CLONE_KEYF_V1         0x01  /* Offered in version 1 of the key set */
#define CLONE_KEYF_RO         0x02  /* Read only, set is refused */
#define CLONE_KEYF_DANGER     0x04  /* Wrong values mute voices or hijack registers */
#define CLONE_KEYF_TYPE       0x08  /* Set routes to CLONE_SET_SIDTYPE */
#define CLONE_KEYF_WIDE       0x10  /* 16 bit value, msb at reg, lsb at reg + 1 */
#define CLONE_KEYF_WRITEONLY  0x20  /* No readback, a set is reported unverified */
#define CLONE_KEYF_U64ONLY    0x40  /* SKPico: exists on the U64 firmware line only */

/* Highest SKPico SID 2 type value on U64 line, key max is the regular line */
#define CLONE_SK_SID2_U64_MAX 6

typedef struct CloneKey {
  uint8_t chip;                /* ChipType */
  const char *name;            /* Lower case key name */
  uint8_t kind;                /* CloneKeyKind */
  const char *label;           /* Text for lists */
  int32_t min;                 /* Lowest value */
  int32_t max;                 /* Highest value */
  const char * const *names;   /* ENUM and FLAG: max - min + 1 names, else NULL */
  uint8_t access;              /* CloneKeyAccess */
  uint8_t reg;                 /* SIDEmu offset or ARM filter item */
  uint8_t mask;                /* Register bits that hold the value */
  uint8_t shift;               /* Shift of the value inside its mask */
  uint8_t flags;               /* CLONE_KEYF_* */
} CloneKey;

/* Value names. A bare number on the command line is always its index */

static const char * const names_type[] = { "6581", "8580" };
static const char * const names_onoff[] = { "off", "on" };
/* ARM filter names: index = signed nibble + max / 2. The chip maker names five strength
 * anchors (follin galway average strong extreme) and both ends and middle of other
 * items (150 215 310, 12000 6000 3000, 30 100 330). Other names are interpolated. */
static const char * const names_arm_strength[] = {
  "follin-", "follin", "follin+", "galway-", "galway", "galway+", "average-", "average",
  "average+", "strong-", "strong", "strong+", "extreme-", "extreme", "extreme+"
};
static const char * const names_arm_6581_lowest[] = { "150hz", "215hz", "310hz" };
static const char * const names_arm_8580_central[] = {
  "12khz", "10khz", "8khz", "6khz", "5khz", "4khz", "3khz"
};
static const char * const names_arm_8580_lowest[] = {
  "30hz", "45hz", "70hz", "100hz", "150hz", "220hz", "330hz"
};
static const char * const names_arm_emulation[] = { "sid", "sfx", "sfx+sid" };
static const char * const names_arm_ntsc[] = { "pal", "ntsc" };
static const char * const names_arm_connection[] = { "wire", "socket" };
static const char * const names_arm_map[] = { "none", "sid-l", "sid-r", "sfx", "sid-m" };
static const char * const names_sk_sid1[] = { "6581", "8580", "8580-digiboost", "none" };
static const char * const names_sk_sid2[] = {
  "6581", "8580", "8580-digiboost", "none", "fmopl", "fm-passive"
};
static const char * const names_sk_sid2_u64[] = {
  "6581", "8580", "8580-digiboost", "none", "6581-pst", "8580-pst", "8580-boost-pst"
};
static const char * const names_sk_clock[] = { "985248", "1022727", "1023440" };
static const char * const names_fs_readback[] = {
  "bitrot-6581", "always-value", "always-00", "bitrot-8580"
};
static const char * const names_fs_extin[] = { "analog", "disabled", "other-sid", "digifix" };
static const char * const names_fs_voices[] = {
  "all", ".23", "1.3", "..3", "12.", ".2.", "1..", "none"
};
static const char * const names_fs_leds[] = { "on", "only-voice", "only-heart", "off" };
static const char * const names_fs_output[] = { "two", "one" };
static const char * const names_bs_filter[] = { "6581", "mixed", "8580" };
static const char * const names_te_filter[] = { "normal", "cb" };
static const char * const names_se_model[] = {
  "r2", "r3", "r4", "r4ar", "r5", "custom1", "custom2", "custom3"
};

/* Rows of the shared ARMSID and ARM2SID key set */
#define ARM_KEYS(CHIP) \
  { (CHIP), "type", CLONE_KEY_ENUM, "Fundamental mode (set through CLONE_SET_SIDTYPE)", 0, 1, \
    names_type, CLONE_ACC_ARM_TYPE, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE }, \
  { (CHIP), "filter-6581-strength", CLONE_KEY_ENUM, "6581 filter strength", 0, 14, \
    names_arm_strength, CLONE_ACC_ARM_FILTER, 0, 0, 0, CLONE_KEYF_V1 }, \
  { (CHIP), "filter-6581-lowest", CLONE_KEY_ENUM, "6581 lowest filter frequency", 0, 2, \
    names_arm_6581_lowest, CLONE_ACC_ARM_FILTER, 1, 0, 0, CLONE_KEYF_V1 }, \
  { (CHIP), "filter-8580-central", CLONE_KEY_ENUM, "8580 central filter frequency", 0, 6, \
    names_arm_8580_central, CLONE_ACC_ARM_FILTER, 2, 0, 0, CLONE_KEYF_V1 }, \
  { (CHIP), "filter-8580-lowest", CLONE_KEY_ENUM, "8580 lowest filter frequency", 0, 6, \
    names_arm_8580_lowest, CLONE_ACC_ARM_FILTER, 3, 0, 0, CLONE_KEYF_V1 }, \
  { (CHIP), "fw-version", CLONE_KEY_VERSION, "Firmware version", 0, 0xFFFF, \
    NULL, CLONE_ACC_ARM_FW, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO }

/* ARM2SID read only memory map row, names count from 0 */
#define ARM_MEM(NAME, KIND, LABEL, MAXV, NAMES, REG, MASK, SHIFT) \
  { CHIP_ARM2SID, (NAME), (KIND), (LABEL), 0, (MAXV), (NAMES), \
    CLONE_ACC_ARM_MEM, (REG), (MASK), (SHIFT), CLONE_KEYF_V1 | CLONE_KEYF_RO }

/* ARM2SID map slot of one C64 address */
#define ARM_MAP(NAME, ADDR, REG, MASK, SHIFT) \
  ARM_MEM(NAME, CLONE_KEY_ENUM, "Memory map slot " ADDR, 4, names_arm_map, REG, MASK, SHIFT)

/* SIDEmu row of one flag bit in a config offset */
#define SE_FLAG(NAME, LABEL, OFF, MASK, SHIFT, EXTRA) \
  { CHIP_SIDEMU, (NAME), CLONE_KEY_FLAG, (LABEL), 0, 1, names_onoff, \
    CLONE_ACC_SE_REG, (OFF), (MASK), (SHIFT), CLONE_KEYF_V1 | (EXTRA) }

/* SIDEmu read only raw value of one config offset */
#define SE_RAW(NAME, LABEL, OFF, EXTRA) \
  { CHIP_SIDEMU, (NAME), CLONE_KEY_HEX, (LABEL), 0, 0xFF, NULL, \
    CLONE_ACC_SE_REG, (OFF), 0xFF, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO | (EXTRA) }

/* SKPico row of one profile byte */
#define SK_INT(NAME, LABEL, IDX, MAX, FLAGS) \
  { CHIP_SKPICO, (NAME), CLONE_KEY_INT, (LABEL), 0, (MAX), NULL, \
    CLONE_ACC_SK_CFG, (IDX), 0, 0, CLONE_KEYF_V1 | (FLAGS) }

/* FPGASID rows of one SID, S is 1 or 2 and the key name prefix */
#define FS_KEYS(S, P) \
  { CHIP_FPGASID, P "quick-type", CLONE_KEY_ENUM, "SID " #S " quick type (set through CLONE_SET_SIDTYPE)", 0, 1, \
    names_type, CLONE_ACC_FS_TYPE, (S), 0x01, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE }, \
  { CHIP_FPGASID, P "filter", CLONE_KEY_ENUM, "SID " #S " filter mode (set with quick-type)", 0, 1, \
    names_type, CLONE_ACC_FS_1F, (S), 0x01, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO }, \
  { CHIP_FPGASID, P "crunchy-dac", CLONE_KEY_ENUM, "SID " #S " crunchy DAC (6581 on, 8580 off)", 0, 1, \
    names_type, CLONE_ACC_FS_1F, (S), 0x02, 1, CLONE_KEYF_V1 }, \
  { CHIP_FPGASID, P "mixed-wave", CLONE_KEY_ENUM, "SID " #S " mixed waveforms", 0, 1, \
    names_type, CLONE_ACC_FS_1F, (S), 0x04, 2, CLONE_KEYF_V1 }, \
  { CHIP_FPGASID, P "reg-delay", CLONE_KEY_ENUM, "SID " #S " register delay", 0, 1, \
    names_type, CLONE_ACC_FS_1F, (S), 0x08, 3, CLONE_KEYF_V1 }, \
  { CHIP_FPGASID, P "readback", CLONE_KEY_ENUM, "SID " #S " register readback", 0, 3, \
    names_fs_readback, CLONE_ACC_FS_1F, (S), 0x30, 4, CLONE_KEYF_V1 }, \
  { CHIP_FPGASID, P "extin", CLONE_KEY_ENUM, "SID " #S " EXT IN source", 0, 3, \
    names_fs_extin, CLONE_ACC_FS_1F, (S), 0xC0, 6, CLONE_KEYF_V1 }, \
  { CHIP_FPGASID, P "digifix", CLONE_KEY_INT, "SID " #S " digifix value (write only, audible with extin digifix)", -128, 127, \
    NULL, CLONE_ACC_FS_1D, (S), 0xFF, 0, CLONE_KEYF_V1 | CLONE_KEYF_WRITEONLY }, \
  { CHIP_FPGASID, P "filter-bias", CLONE_KEY_INT, "SID " #S " 6581 filter bias", -8, 7, \
    NULL, CLONE_ACC_FS_1C, (S), 0x0F, 0, CLONE_KEYF_V1 }, \
  { CHIP_FPGASID, P "voices", CLONE_KEY_ENUM, "SID " #S " enabled voices (a dot is a muted voice)", 0, 7, \
    names_fs_voices, CLONE_ACC_FS_1E, (S), 0x70, 4, CLONE_KEYF_V1 }

/* FPGASID read only diagnostic: first register, byte count, little endian */
#define FS_DIAG(NAME, LABEL, REG, COUNT, LE, MAXV, EXTRA) \
  { CHIP_FPGASID, (NAME), CLONE_KEY_HEX, (LABEL), 0, (MAXV), NULL, \
    CLONE_ACC_FS_DIAG, (REG), (LE), (COUNT), CLONE_KEYF_V1 | CLONE_KEYF_RO | (EXTRA) }

/* The key table, rows grouped per chip */
static const CloneKey cfg_clone_key_table[] = {
  /* PDsid, one SID, no raw writable key */
  { CHIP_PDSID, "type", CLONE_KEY_ENUM, "SID type (set through CLONE_SET_SIDTYPE)", 0, 1,
    names_type, CLONE_ACC_PD_TYPE, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE },
  { CHIP_PDSID, "fw-version", CLONE_KEY_HEX, "Firmware version byte", 0, 0xFF,
    NULL, CLONE_ACC_PD_FW, 0, 0xFF, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },

  /* ARMSID, one SID, filters live in chip RAM and are lost at power off */
  ARM_KEYS(CHIP_ARMSID),

  /* ARM2SID, N = 1 left channel, N = 2 right channel */
  ARM_KEYS(CHIP_ARM2SID),
  ARM_MEM("emulation", CLONE_KEY_ENUM, "Emulation mode", 2, names_arm_emulation, 0, 0x03, 0),
  ARM_MEM("ntsc-fm-ref", CLONE_KEY_ENUM, "FM frequency reference", 1, names_arm_ntsc, 0, 0x04, 2),
  ARM_MEM("downmix", CLONE_KEY_FLAG, "Down-mix to mono", 1, names_onoff, 2, 0x01, 0),
  ARM_MEM("connection", CLONE_KEY_ENUM, "Pin connection", 1, names_arm_connection, 3, 0x01, 0),
  ARM_MAP("map0", "$D400", 4, 0x0F, 0),
  ARM_MAP("map1", "$D420", 4, 0xF0, 4),
  ARM_MAP("map2", "$D500", 5, 0x0F, 0),
  ARM_MAP("map3", "$D520", 5, 0xF0, 4),
  ARM_MAP("map4", "$DE00", 6, 0x0F, 0),
  ARM_MAP("map5", "$DE20", 6, 0xF0, 4),
  ARM_MAP("map6", "$DF00", 7, 0x0F, 0),
  ARM_MAP("map7", "$DF20", 7, 0xF0, 4),

  /* SIDEmu, one SID, changes stay in chip RAM until --clone-sync */
  { CHIP_SIDEMU, "model", CLONE_KEY_ENUM, "SID model (set through CLONE_SET_SIDTYPE)", 0, 7,
    names_se_model, CLONE_ACC_SE_MODEL, 0, 0x07, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE },
  SE_FLAG("osc1", "Oscillator 1 enable", 0x00, 0x08, 3, CLONE_KEYF_DANGER),
  SE_FLAG("osc2", "Oscillator 2 enable", 0x00, 0x10, 4, CLONE_KEYF_DANGER),
  SE_FLAG("osc3", "Oscillator 3 enable", 0x00, 0x20, 5, CLONE_KEYF_DANGER),
  SE_FLAG("extin", "EXT IN enable", 0x00, 0x40, 6, 0),
  SE_FLAG("filter", "Filter enable", 0x00, 0x80, 7, 0),
  SE_FLAG("leds", "LEDs", 0x01, 0x01, 0, 0),
  SE_FLAG("speech", "Speech", 0x01, 0x02, 1, 0),
  { CHIP_SIDEMU, "pot-smoothing-x", CLONE_KEY_INT, "Pot X smoothing", 0, 15, NULL,
    CLONE_ACC_SE_REG, 0x08, 0xF0, 4, CLONE_KEYF_V1 },
  { CHIP_SIDEMU, "pot-smoothing-y", CLONE_KEY_INT, "Pot Y smoothing", 0, 15, NULL,
    CLONE_ACC_SE_REG, 0x08, 0x0F, 0, CLONE_KEYF_V1 },
  SE_RAW("test-signal-bits", "Test signal bits (meaning unknown)", 0x02, 0),
  SE_RAW("test-signal-speed", "Test signal speed (meaning unknown)", 0x03, 0),
  { CHIP_SIDEMU, "output-bias", CLONE_KEY_HEX, "Output bias, 16 bit (meaning unknown)", 0, 0xFFFF,
    NULL, CLONE_ACC_SE_REG, 0x04, 0xFF, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO | CLONE_KEYF_WIDE },
  SE_RAW("jp1-function", "Jumper 1 function (meaning unknown)", 0x06, 0),
  SE_RAW("jp2-function", "Jumper 2 function (meaning unknown)", 0x07, 0),

  /* SKPico, profile 0. Index in brackets, [10] and [11] differ on the U64 line */
  { CHIP_SKPICO, "sid1-type", CLONE_KEY_ENUM, "SID 1 type [0] (6581, 8580 and 8580-digiboost through CLONE_SET_SIDTYPE, none is display only)",
    0, 3, names_sk_sid1, CLONE_ACC_SK_TYPE, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE },
  SK_INT("sid1-digiboost", "SID 1 digiboost [1]", 1, 15, 0),
  SK_INT("sid1-volume", "SID 1 volume [3]", 3, 14, 0),
  { CHIP_SKPICO, "sid2-type", CLONE_KEY_ENUM,
    "SID 2 type [8] (6581, 8580, 8580-digiboost through CLONE_SET_SIDTYPE; regular firmware: fmopl too, none and fm-passive "
    "are display only; U64 firmware: none and pseudo stereo by profile write, no FMOpl)",
    0, 5, names_sk_sid2, CLONE_ACC_SK_TYPE, 8, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE },
  SK_INT("sid2-digiboost", "SID 2 digiboost [9]", 9, 15, 0),
  { CHIP_SKPICO, "sid2-volume", CLONE_KEY_INT, "SID 2 volume [11], [10] on U64 firmware",
    0, 14, NULL, CLONE_ACC_SK_CFG, 11, 10, 0, CLONE_KEYF_V1 },
  { CHIP_SKPICO, "fm-volume", CLONE_KEY_INT, "SFX/FM volume [11], U64 firmware only",
    0, 14, NULL, CLONE_ACC_SK_CFG, 11, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_U64ONLY },
  SK_INT("panning", "Panning [12]", 12, 14, 0),
  SK_INT("balance", "Balance [58]", 58, 14, 0),
  { CHIP_SKPICO, "digidetect", CLONE_KEY_FLAG, "Digi detect [61]", 0, 1, names_onoff,
    CLONE_ACC_SK_CFG, 61, 0, 0, CLONE_KEYF_V1 },
  { CHIP_SKPICO, "clockspeed", CLONE_KEY_ENUM, "Clock speed [59], the board rewrites it", 0, 2, names_sk_clock,
    CLONE_ACC_SK_CFG, 59, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },
  { CHIP_SKPICO, "register-read", CLONE_KEY_FLAG, "Register read [2], forced on by the board", 0, 1, names_onoff,
    CLONE_ACC_SK_CFG, 2, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },
  { CHIP_SKPICO, "trigger", CLONE_KEY_HEX, "Paddle trigger [57] (range unknown)", 0, 0xFF, NULL,
    CLONE_ACC_SK_CFG, 57, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },
  { CHIP_SKPICO, "pot-filter", CLONE_KEY_HEX, "Paddle pot filter [60] (range unknown)", 0, 0xFF, NULL,
    CLONE_ACC_SK_CFG, 60, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },
  { CHIP_SKPICO, "fw-version", CLONE_KEY_STRING, "Firmware version string, U before DAC64 or PWM64 on U64 firmware", 0, 0, NULL,
    CLONE_ACC_SK_VER, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },

  /* FPGASID, live values only, SID 2 needs FPGA revision 7 or higher */
  FS_KEYS(1, "sid1-"),
  FS_KEYS(2, "sid2-"),
  { CHIP_FPGASID, "leds", CLONE_KEY_ENUM, "LED mode (bit 0 SID 1, bit 1 SID 2, a set bit turns the LED function off)", 0, 3,
    names_fs_leds, CLONE_ACC_FS_LEDS, 0, 0, 0, CLONE_KEYF_V1 },
  { CHIP_FPGASID, "output-mode", CLONE_KEY_ENUM, "Output mode (two signals or one mono mix)", 0, 1,
    names_fs_output, CLONE_ACC_FS_1E, 1, 0x08, 3, CLONE_KEYF_V1 },
  FS_DIAG("fpgasid-id", "FPGASID identifier", 0x00, 2, 1, 0xFFFF, CLONE_KEYF_WIDE),
  FS_DIAG("cpld-rev", "CPLD revision", 0x02, 1, 0, 0xFF, 0),
  FS_DIAG("fpga-rev", "FPGA revision", 0x03, 1, 0, 0xFF, 0),
  FS_DIAG("pca-rev", "PCA revision", 0x0D, 1, 0, 0xFF, 0),
  FS_DIAG("select-pins", "Select pins", 0x0E, 1, 0, 0xFF, 0),
  FS_DIAG("stored-a-sid1", "Stored slot A SID 1: digifix, stereo, mode", 0x0F, 3, 0, 0xFFFFFF, 0),
  FS_DIAG("stored-a-sid2", "Stored slot A SID 2: digifix, stereo, mode", 0x12, 3, 0, 0xFFFFFF, 0),
  FS_DIAG("stored-b-sid1", "Stored slot B SID 1: digifix, stereo, mode", 0x15, 3, 0, 0xFFFFFF, 0),
  FS_DIAG("stored-b-sid2", "Stored slot B SID 2: digifix, stereo, mode", 0x18, 3, 0, 0xFFFFFF, 0),

  /* BackSID, one SID, filter type is the only writable setting */
  { CHIP_BACKSID, "filter", CLONE_KEY_ENUM, "Filter type (set through CLONE_SET_SIDTYPE, mixed is display only)", 0, 2,
    names_bs_filter, CLONE_ACC_BS_TYPE, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE },
  { CHIP_BACKSID, "fw-version", CLONE_KEY_VERSION3, "Firmware version", 0, 0xFFFFFF, NULL,
    CLONE_ACC_BS_INFO, 0x40, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },
  { CHIP_BACKSID, "hw-rev", CLONE_KEY_HEX, "Hardware revision", 0, 0xFF, NULL,
    CLONE_ACC_BS_INFO, 0x45, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_RO },

  /* TESID, one SID, write only, settings are lost at power off.
   * The alt- keys go in one write, a set sends the ones not given as off */
  { CHIP_TESID, "type", CLONE_KEY_ENUM, "SID type (set through CLONE_SET_SIDTYPE)", 0, 1,
    names_type, CLONE_ACC_TE_TYPE, 0, 0, 0, CLONE_KEYF_V1 | CLONE_KEYF_TYPE | CLONE_KEYF_WRITEONLY },
  { CHIP_TESID, "filter", CLONE_KEY_ENUM, "Filter mode, cb is circuit-bent", 0, 1,
    names_te_filter, CLONE_ACC_TE_FILTER, 0, 0x01, 0, CLONE_KEYF_V1 | CLONE_KEYF_WRITEONLY },
  { CHIP_TESID, "alt-triangle", CLONE_KEY_FLAG, "NES-style triangle", 0, 1,
    names_onoff, CLONE_ACC_TE_WAVE, 0, 0x01, 0, CLONE_KEYF_V1 | CLONE_KEYF_WRITEONLY },
  { CHIP_TESID, "alt-saw", CLONE_KEY_FLAG, "Sine instead of saw", 0, 1,
    names_onoff, CLONE_ACC_TE_WAVE, 0, 0x02, 0, CLONE_KEYF_V1 | CLONE_KEYF_WRITEONLY },
  { CHIP_TESID, "alt-pulse", CLONE_KEY_FLAG, "Big square swarm instead of pulse, pulse width sets its width", 0, 1,
    names_onoff, CLONE_ACC_TE_WAVE, 0, 0x04, 0, CLONE_KEYF_V1 | CLONE_KEYF_WRITEONLY },
  { CHIP_TESID, "alt-noise", CLONE_KEY_FLAG, "NES-style 15 bit noise", 0, 1,
    names_onoff, CLONE_ACC_TE_WAVE, 0, 0x08, 0, CLONE_KEYF_V1 | CLONE_KEYF_WRITEONLY },
};

#define CFG_CLONE_KEY_COUNT (sizeof(cfg_clone_key_table) / sizeof(cfg_clone_key_table[0]))

#ifdef __cplusplus
  }
#endif

#endif /* _CFG_CLONE_KEYS_H_ */
