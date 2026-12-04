/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_skpico_ops.c
 * This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
 * File author: LouD
 *
 * Copyright (c) 2024-2026 LouD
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

#include <globals.h>
#include <usbsid_constants.h>
#include <logging.h>
#include <clone_chip.h>
#include <clone_skpico.h>


/* Config profile used for type changes */
#define SKPICO_PROFILE         0

/* Config indexes of the SID types */
#define SKPICO_CFG_SID1_TYPE   0
#define SKPICO_CFG_SID2_TYPE   8

/* Config index of the SID 2 IO line, regular firmware only.
 * Ultimate64 firmware holds the SID 2 volume at this index. */
#define SKPICO_CFG_SID2_IO     10

/* SID 2 IO line A5, only SID 2 line the board wires */
#define SKPICO_SID2_IO_A5      1

/* SID type values of the config */
#define SKPICO_TYPE_6581       0
#define SKPICO_TYPE_8580       1
#define SKPICO_TYPE_8580_DB    2  /* 8580 with DigiBoost */
#define SKPICO_TYPE_NONE       3
#define SKPICO_TYPE_FM         4  /* FMOpl, second SID only, regular firmware */
#define SKPICO_TYPE_FM_PASSIVE 5  /* FMOpl write only, second SID only, regular firmware */

/* Second SID values 4 to 6 of the Ultimate64 firmware: pseudo stereo */
#define SKPICO_TYPE_U64_PST_6581    4  /* 6581 pseudo stereo */
#define SKPICO_TYPE_U64_PST_8580    5  /* 8580 pseudo stereo */
#define SKPICO_TYPE_U64_PST_8580_DB 6  /* 8580 with DigiBoost pseudo stereo */

/* Settle wait after a RAM apply, same as 1541Ultimate-II */
#define SKPICO_APPLY_WAIT_MS   5

/* Unused SID slot address */
#define SKPICO_NO_ADDR         0xFF


/* Profile config buffer of the ops */
static uint8_t skpico_ops_cfg[SKPICO_CFG_SIZE];

/**
 * @brief Raw type byte and SID 2 IO byte before the last successful set_type
 */
typedef struct SkpicoUndo
{
  bool    armed;     /* Set by a successful set_type, cleared by set_type entry and restore */
  uint8_t chip;      /* First SID address of the chip */
  uint8_t idx;       /* Config index of the type byte */
  uint8_t value;     /* Raw value before the write */
  bool    io_armed;  /* Same set_type changed config[10] */
  uint8_t io_value;  /* Raw config[10] before the write */
} SkpicoUndo;

static SkpicoUndo skpico_undo = { .armed = false };


/**
 * @brief Resolve config address of the chip for a SID slot
 * @note Config registers answer at first SID address only, the
 *       second SID address is looked up in board config
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t *chip receives the first SID address
 * @return true when the address is known
 */
static bool skpico_chip_addr(uint8_t base, uint8_t sid_idx, uint8_t *chip)
{
  uint8_t addr = SKPICO_NO_ADDR;
  if (sid_idx == 0) {
    addr = base;
  } else if (sid_idx == 1) {
    addr = clone_chip_base(base);
  }
  if (addr == SKPICO_NO_ADDR) return false;
  *chip = addr;
  return true;
}

/**
 * @brief Return config index of the SID type for a SID index
 *
 * @param uint8_t sid_idx 0 or 1
 * @return uint8_t config index
 */
static uint8_t skpico_type_index(uint8_t sid_idx)
{
  return ((sid_idx == 0) ? SKPICO_CFG_SID1_TYPE : SKPICO_CFG_SID2_TYPE);
}

/**
 * @brief Check a profile config read before writing it back
 *
 * @param const uint8_t *cfg
 * @param bool is_u64 true on Ultimate64 firmware, SID 2 accepts up to 6
 * @return true when no byte is a command value and both types are in range
 */
static bool skpico_cfg_valid(const uint8_t *cfg, bool is_u64)
{
  for (int i = 0; i < SKPICO_CFG_SIZE; i++) {
    if (cfg[i] >= SKPICO_CFG_CMD_MIN) {
      usERR("SIDKick-pico config byte %d holds $%02x, refused\n", i, cfg[i]);
      return false;
    }
  }
  uint8_t sid2_max = (is_u64 ? SKPICO_TYPE_U64_PST_8580_DB : SKPICO_TYPE_FM_PASSIVE);
  if ((cfg[SKPICO_CFG_SID1_TYPE] > SKPICO_TYPE_NONE)
      || (cfg[SKPICO_CFG_SID2_TYPE] > sid2_max)) {
    usERR("SIDKick-pico config types $%02x $%02x out of range, refused\n",
      cfg[SKPICO_CFG_SID1_TYPE], cfg[SKPICO_CFG_SID2_TYPE]);
    return false;
  }
  return true;
}

/**
 * @brief Select A5 as SID 2 IO line in a profile config buffer
 * @note Regular firmware with dual SID on the socket only. A freshly
 *       flashed chip holds 0 (CS), the board wires A5 only.
 *       Ultimate64 firmware holds SID 2 volume in config[10], the
 *       buffer stays untouched there.
 *
 * @param uint8_t chip first SID address of the chip
 * @param uint8_t *cfg profile config buffer
 * @param bool is_u64 firmware line from the same session read
 * @param uint8_t *prev receives config[10] before the change
 * @return true when config[10] changed
 */
static bool skpico_select_a5(uint8_t chip, uint8_t *cfg, bool is_u64, uint8_t *prev)
{
  *prev = cfg[SKPICO_CFG_SID2_IO];
  if (is_u64 || !clone_skpico_dualsid(chip)) return false;
  if (cfg[SKPICO_CFG_SID2_IO] == SKPICO_SID2_IO_A5) return false;
  cfg[SKPICO_CFG_SID2_IO] = SKPICO_SID2_IO_A5;
  return true;
}

/**
 * @brief Read the SID type from config profile 0
 * @note SID 1 reads config[0], SID 2 reads config[8]. On Ultimate64
 *       firmware config[8] 0 to 2 select a SID at A5 of the socket and
 *       4 to 6 pseudo stereo. SID 2 checks whole profile and reports
 *       SID_NA for none and pseudo stereo: chip answered, the SID
 *       holds no SID type. SID 1 reports SID_UNKNOWN for none, boot
 *       detection stores the SID 1 result. Logs a warning for SID 2
 *       set to none on the Ultimate64 firmware, no extra bus access.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t *variant may be NULL, 1 for 8580 DigiBoost
 * @return SIDType SID_UNKNOWN for failed reads and invalid values
 */
static SIDType skpico_read_type(uint8_t base, uint8_t sid_idx, uint8_t *variant)
{
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  uint8_t chip;
  if (!skpico_chip_addr(base, sid_idx, &chip)) return SID_UNKNOWN;

  /* SID 1 skips the version read, boot detection reads SID 1 */
  bool is_u64 = false;
  skpico_session_read(chip, SKPICO_PROFILE, skpico_ops_cfg, ((sid_idx == 1) ? &is_u64 : NULL));
  /* SID 2: a failed or invalid profile read gives no type */
  if ((sid_idx == 1) && !skpico_cfg_valid(skpico_ops_cfg, is_u64)) return SID_UNKNOWN;

  uint8_t raw = skpico_ops_cfg[skpico_type_index(sid_idx)];
  /* Warn on dual SID without a SID at A5, SID 2 reads require dual SID */
  if ((sid_idx == 1) && is_u64 && (raw == SKPICO_TYPE_NONE)) {
    usWRN("SIDKick-pico @ $%02x: dual SID on, Ultimate64 firmware SID 2 set to none\n", chip);
  }

  switch (raw) {
    case SKPICO_TYPE_6581:
      return SID_6581;
    case SKPICO_TYPE_8580:
      return SID_8580;
    case SKPICO_TYPE_8580_DB:
      if (variant != NULL) *variant = CLONE_VARIANT_SKPICO_DIGIBOOST;
      return SID_8580;
    case SKPICO_TYPE_NONE:
      return ((sid_idx == 1) ? SID_NA : SID_UNKNOWN);
    case SKPICO_TYPE_FM:          /* SKPICO_TYPE_U64_PST_6581 on Ultimate64 firmware */
    case SKPICO_TYPE_FM_PASSIVE:  /* SKPICO_TYPE_U64_PST_8580 on Ultimate64 firmware */
      if (sid_idx != 1) return SID_UNKNOWN;
      /* Pseudo stereo on the Ultimate64 firmware, never FMOpl */
      return (is_u64 ? SID_NA : SID_FMOPL);
    case SKPICO_TYPE_U64_PST_8580_DB:
      return (((sid_idx == 1) && is_u64) ? SID_NA : SID_UNKNOWN);
    default: /* Invalid values */
      return SID_UNKNOWN;
  }
}

/**
 * @brief Set the SID type in config profile 0 and apply it in RAM
 * @note Reads whole profile, changes its type byte only, writes the
 *       profile back and applies with $1d $FE. FMOpl changes only the chip
 *       setting, never board FMOpl routing. Ultimate64
 *       firmware takes SID 2 types 6581 and 8580 at A5 of the socket and
 *       refuses FMOpl. On regular firmware with dual SID on its
 *       socket the same write selects A5 for SID 2 in config[10]. Every
 *       failure returns before the profile write. A successful write
 *       arms the undo of skpico_restore().
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @param SIDType type SID_6581, SID_8580 or SID_FMOPL (SID 2)
 * @param uint8_t variant 1 = 8580 DigiBoost
 * @return CloneStatus
 */
static CloneStatus skpico_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  skpico_undo.armed = false;
  uint8_t value;
  switch (type) {
    case SID_6581:
      if (variant != CLONE_VARIANT_DEFAULT) return CLONE_ERR_UNSUPPORTED;
      value = SKPICO_TYPE_6581;
      break;
    case SID_8580:
      if (variant == CLONE_VARIANT_DEFAULT) {
        value = SKPICO_TYPE_8580;
      } else if (variant == CLONE_VARIANT_SKPICO_DIGIBOOST) {
        value = SKPICO_TYPE_8580_DB;
      } else {
        return CLONE_ERR_UNSUPPORTED;
      }
      break;
    case SID_FMOPL:
      if ((sid_idx != 1) || (variant != CLONE_VARIANT_DEFAULT)) return CLONE_ERR_UNSUPPORTED;
      value = SKPICO_TYPE_FM; /* FMOpl on, verify on board */
      break;
    default:
      return CLONE_ERR_ARGS;
  }
  uint8_t chip;
  if (!skpico_chip_addr(base, sid_idx, &chip)) return CLONE_ERR_NO_SOCKET;

  bool is_u64 = false;
  skpico_session_read(chip, SKPICO_PROFILE, skpico_ops_cfg, &is_u64);
  if (is_u64 && (type == SID_FMOPL)) {
    usERR("SIDKick-pico @ $%02x SID %u: FMOpl is not available on Ultimate64 firmware, refused\n",
      chip, sid_idx);
    return CLONE_ERR_UNSUPPORTED;
  }
  if (!skpico_cfg_valid(skpico_ops_cfg, is_u64)) return CLONE_ERR_IO;

  uint8_t idx = skpico_type_index(sid_idx);
  uint8_t prev = skpico_ops_cfg[idx];
  skpico_ops_cfg[idx] = value;
  uint8_t io_prev;
  bool io_set = skpico_select_a5(chip, skpico_ops_cfg, is_u64, &io_prev);
  if (!skpico_session_write(chip, SKPICO_PROFILE, skpico_ops_cfg, false)) return CLONE_ERR_IO;
  skpico_undo.chip = chip;
  skpico_undo.idx = idx;
  skpico_undo.value = prev;
  skpico_undo.io_armed = io_set;
  skpico_undo.io_value = io_prev;
  skpico_undo.armed = true;
  sleep_ms(SKPICO_APPLY_WAIT_MS);
  usSID("SIDKick-pico @ $%02x config[%u] $%02x -> $%02x applied in RAM\n", chip, idx, prev, value);
  if (io_set) {
    usSID("SIDKick-pico @ $%02x config[%u] $%02x -> $%02x: SID 2 on A5, applied in RAM\n",
      chip, SKPICO_CFG_SID2_IO, io_prev, SKPICO_SID2_IO_A5);
  }
  return CLONE_OK;
}

/**
 * @brief Put back raw bytes of the last successful set_type
 * @note Restores none, pseudo stereo and passive FMOpl values exactly,
 *       and config[10] when the same set_type changed it. Never writes
 *       config[10] on the Ultimate64 firmware. Leaves chip untouched
 *       when no undo is armed or the undo belongs to another SID. Applies
 *       in RAM with $1d $FE.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @return CloneStatus
 */
static CloneStatus skpico_restore(uint8_t base, uint8_t sid_idx)
{
  if (!skpico_undo.armed) return CLONE_OK; /* Last set_type wrote nothing */
  skpico_undo.armed = false;
  uint8_t chip;
  if (!skpico_chip_addr(base, sid_idx, &chip)
      || (chip != skpico_undo.chip) || (skpico_type_index(sid_idx) != skpico_undo.idx)) {
    usERR("SIDKick-pico restore refused: undo belongs to $%02x config[%u]\n",
      skpico_undo.chip, skpico_undo.idx);
    return CLONE_ERR_ARGS;
  }

  bool is_u64 = false;
  skpico_session_read(chip, SKPICO_PROFILE, skpico_ops_cfg, &is_u64);
  if (!skpico_cfg_valid(skpico_ops_cfg, is_u64)) return CLONE_ERR_IO;

  uint8_t cur = skpico_ops_cfg[skpico_undo.idx];
  skpico_ops_cfg[skpico_undo.idx] = skpico_undo.value;
  bool io_restore = (skpico_undo.io_armed && !is_u64);
  uint8_t io_cur = skpico_ops_cfg[SKPICO_CFG_SID2_IO];
  if (io_restore) skpico_ops_cfg[SKPICO_CFG_SID2_IO] = skpico_undo.io_value;
  if (skpico_undo.io_armed && is_u64) {
    usERR("SIDKick-pico @ $%02x reports Ultimate64 firmware, config[%u] left as is\n",
      chip, SKPICO_CFG_SID2_IO);
  }
  if (!skpico_cfg_valid(skpico_ops_cfg, is_u64)) return CLONE_ERR_IO;
  if (!skpico_session_write(chip, SKPICO_PROFILE, skpico_ops_cfg, false)) return CLONE_ERR_IO;
  sleep_ms(SKPICO_APPLY_WAIT_MS);
  usSID("SIDKick-pico @ $%02x config[%u] $%02x -> $%02x restored in RAM\n",
    chip, skpico_undo.idx, cur, skpico_undo.value);
  if (io_restore) {
    usSID("SIDKick-pico @ $%02x config[%u] $%02x -> $%02x restored in RAM\n",
      chip, SKPICO_CFG_SID2_IO, io_cur, skpico_undo.io_value);
  }
  return CLONE_OK;
}

/**
 * @brief Write RAM config of the chip to its flash
 * @note Reads profile 0, writes it back and stores with $1d $FF. On
 *       regular firmware with dual SID on its socket the write selects A5
 *       for SID 2 in config[10], every other byte stays as read.
 *
 * @param uint8_t base first SID address of the socket
 * @return CloneStatus
 */
static CloneStatus skpico_save(uint8_t base)
{
  if (base == SKPICO_NO_ADDR) return CLONE_ERR_NO_SOCKET;
  bool is_u64 = false;
  skpico_session_read(base, SKPICO_PROFILE, skpico_ops_cfg, &is_u64);
  if (!skpico_cfg_valid(skpico_ops_cfg, is_u64)) return CLONE_ERR_IO;
  uint8_t io_prev;
  bool io_set = skpico_select_a5(base, skpico_ops_cfg, is_u64, &io_prev);
  if (!skpico_session_write(base, SKPICO_PROFILE, skpico_ops_cfg, true)) return CLONE_ERR_IO;
  if (io_set) {
    usSID("SIDKick-pico @ $%02x config[%u] $%02x -> $%02x: SID 2 on A5\n",
      base, SKPICO_CFG_SID2_IO, io_prev, SKPICO_SID2_IO_A5);
  }
  usSID("SIDKick-pico @ $%02x config written to flash\n", base);
  return CLONE_OK;
}

/**
 * @brief SIDKick-pico ops, SID1 type in config[0], SID2 type in config[8]
 * @note $1d $FE applies live, $1d $FF applies and writes flash.
 *       FMOpl on SID2 needs the regular firmware. Ultimate64 firmware
 *       answers SID2 at A5 of its socket, its FMOpl needs an A8/IO pad,
 *       which the board does not wire. CLONE_CAPS drops FMOpl for a
 *       socket with Ultimate64 firmware, see clone_get_caps(). On the
 *       regular firmware with dual SID on, set_type and save select A5
 *       for SID 2 in config[10].
 */
const CloneOps clone_ops_skpico = {
  .name = "SIDKick-pico",
  .chip = CHIP_SKPICO,
  .caps = {
    .sid_mask        = (CLONE_SID_BIT(0) | CLONE_SID_BIT(1)),
    .types           = {
      (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)),
      (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580) | CLONE_TYPE_BIT(SID_FMOPL)), /* FMOpl: verify on board, regular firmware only */
    },
    .variants_8580   = (CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT)
                      | CLONE_VARIANT_BIT(CLONE_VARIANT_SKPICO_DIGIBOOST)),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .persist         = CLONE_PERSIST_EXPLICIT,
    .fm_per_sid      = true,
    .fm_unverifiable = false, /* config[8] reads back FMOpl */
  },
  .read_type = skpico_read_type,
  .set_type  = skpico_set_type,
  .save      = skpico_save,
  .raw_read  = NULL,
  .raw_write = NULL,
  .restore   = skpico_restore,
};
