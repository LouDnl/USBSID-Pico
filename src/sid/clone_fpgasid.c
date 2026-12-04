/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_fpgasid.c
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
#include <bus.h>
#include <clone_chip.h>
#include <clone_fpgasid.h>


/* Magic cookie registers, first SID only */
#define FPGASID_REG_MAGIC_LO   0x19
#define FPGASID_REG_MAGIC_HI   0x1a
/* Config mode register SID type */
#define FPGASID_REG_MODE       0x1f
/* Diag mode registers */
#define FPGASID_DIA_IDLO       0x00
#define FPGASID_DIA_IDHI       0x01
#define FPGASID_DIA_REVF       0x03

/* Magic cookies */
#define FPGASID_COOKIE_HI      0x65  /* Config modes */
#define FPGASID_COOKIE_SID1    0x80  /* Config SID1, SID2 write protected */
#define FPGASID_COOKIE_SWAP    0x82  /* Config swap, SID2 config at the SID1 offsets */
#define FPGASID_DIAG_LO        0xEE
#define FPGASID_DIAG_HI        0xAB
#define FPGASID_NORMAL         0x00  /* Any other value leaves config and diag mode */

/* Lowest FPGA revision with config swap mode */
#define FPGASID_SWAP_MIN_REV   7

/* Mode register type bits: readback, reg delay, mixed wave, DAC, filter */
#define FPGASID_MODE_TYPE_MASK 0x3F
#define FPGASID_MODE_6581      0x00
#define FPGASID_MODE_8580      0x3F
#define FPGASID_MODE_FILTER    0x01  /* Analog filter, 0 = 6581, 1 = 8580 */

/* Unused SID slot address */
#define FPGASID_NO_ADDR        0xFF


/**
 * @brief Write a magic cookie to first SID of the chip
 *
 * @param uint8_t chip first SID address
 * @param uint8_t lo
 * @param uint8_t hi
 */
static void fpgasid_cookie(uint8_t chip, uint8_t lo, uint8_t hi)
{
  cycled_write_operation((FPGASID_REG_MAGIC_LO + chip), lo, 6);
  cycled_write_operation((FPGASID_REG_MAGIC_HI + chip), hi, 6);
  return;
}

/**
 * @brief Leave config and diag mode
 *
 * @param uint8_t chip first SID address
 */
static void fpgasid_leave(uint8_t chip)
{
  fpgasid_cookie(chip, FPGASID_NORMAL, FPGASID_NORMAL);
  return;
}

/**
 * @brief Read the FPGA revision in diag mode
 *
 * @param uint8_t chip first SID address
 * @return uint8_t FPGA revision, 0 when the identifier does not match
 */
static uint8_t fpgasid_fpga_revision(uint8_t chip)
{
  fpgasid_cookie(chip, FPGASID_DIAG_LO, FPGASID_DIAG_HI);
  uint8_t id_lo = cycled_read_operation((FPGASID_DIA_IDLO + chip), 4);
  uint8_t id_hi = cycled_read_operation((FPGASID_DIA_IDHI + chip), 4);
  uint8_t rev = cycled_read_operation((FPGASID_DIA_REVF + chip), 4);
  fpgasid_leave(chip);
  if ((uint16_t)((id_hi << 8) | id_lo) != FPGASID_ID) {
    usERR("FPGASID @ $%02x identifier $%02x%02x mismatch\n", chip, id_hi, id_lo);
    return 0;
  }
  return rev;
}

/**
 * @brief Enter config mode that shows the mode register of one SID
 * @note Checks the diag mode identifier first. SID 1 uses cookie $6580,
 *       SID 2 uses swap mode $6582 which maps SID 2 config to the
 *       SID 1 offsets and needs FPGA revision 7 or later. Leaves diag
 *       mode and opens no config mode when it returns false.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t *chip receives the first SID address
 * @return true when config mode is open, the caller leaves it
 */
static bool fpgasid_enter(uint8_t base, uint8_t sid_idx, uint8_t *chip)
{
  uint8_t addr = ((sid_idx == 0) ? base : (sid_idx == 1) ? clone_chip_base(base) : FPGASID_NO_ADDR);
  if (addr == FPGASID_NO_ADDR) return false;
  uint8_t rev = fpgasid_fpga_revision(addr);
  if (rev == 0) return false;
  uint8_t cookie = FPGASID_COOKIE_SID1;
  if (sid_idx == 1) {
    if (rev < FPGASID_SWAP_MIN_REV) {
      usERR("FPGASID @ $%02x FPGA revision %u has no config swap mode\n", addr, rev);
      return false;
    }
    cookie = FPGASID_COOKIE_SWAP;
  }
  fpgasid_cookie(addr, cookie, FPGASID_COOKIE_HI);
  *chip = addr;
  return true;
}

/**
 * @brief Read live SID type from the config mode register
 * @note Reports the analog filter bit. Config mode reads return
 *       running config, as the ConfiGuru tool reads it. Whether this
 *       equals the flash slot loaded at power up: verify on board.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t *variant may be NULL, always 0
 * @return SIDType SID_6581, SID_8580 or SID_UNKNOWN
 */
static SIDType fpgasid_read_type(uint8_t base, uint8_t sid_idx, uint8_t *variant)
{
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  uint8_t chip;
  if (!fpgasid_enter(base, sid_idx, &chip)) return SID_UNKNOWN;
  uint8_t mode = cycled_read_operation((FPGASID_REG_MODE + chip), 4);
  fpgasid_leave(chip);
  return ((mode & FPGASID_MODE_FILTER) ? SID_8580 : SID_6581);
}

/**
 * @brief Set live SID type with a read-modify-write of the mode register
 * @note Sets bits 5..0 like quick type select (filter, DAC, mixed
 *       wave, reg delay, readback bitrot), keeps the EXTIN source in
 *       bits 7..6. RAM only, the flash save is not offered.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 or 1
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant 0 only
 * @return CloneStatus
 */
static CloneStatus fpgasid_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  if (variant != CLONE_VARIANT_DEFAULT) return CLONE_ERR_UNSUPPORTED;
  uint8_t bits;
  switch (type) {
    case SID_6581: bits = FPGASID_MODE_6581; break;
    case SID_8580: bits = FPGASID_MODE_8580; break;
    default:       return CLONE_ERR_UNSUPPORTED;
  }
  uint8_t chip;
  if (!fpgasid_enter(base, sid_idx, &chip)) return CLONE_ERR_UNSUPPORTED;
  uint8_t mode = cycled_read_operation((FPGASID_REG_MODE + chip), 4);
  uint8_t want = (uint8_t)((mode & (uint8_t)~FPGASID_MODE_TYPE_MASK) | bits);
  cycled_write_operation((FPGASID_REG_MODE + chip), want, 6);
  uint8_t check = cycled_read_operation((FPGASID_REG_MODE + chip), 4);
  fpgasid_leave(chip);
  if (check != want) {
    usERR("FPGASID @ $%02x SID %u mode $%02x -> $%02x reads $%02x\n", chip, sid_idx, mode, want, check);
    return CLONE_ERR_IO;
  }
  usSID("FPGASID @ $%02x SID %u mode $%02x -> $%02x\n", chip, sid_idx, mode, want);
  return CLONE_OK;
}

/**
 * @brief FPGASID ops, two SIDs, type via config mode register $1f
 * @note Config mode writes are RAM only. Flash save runs in flash
 *       mode and can brick the FPGA config, it is not offered: a type
 *       change counts as volatile.
 */
const CloneOps clone_ops_fpgasid = {
  .name = "FPGASID",
  .chip = CHIP_FPGASID,
  .caps = {
    .sid_mask        = (CLONE_SID_BIT(0) | CLONE_SID_BIT(1)),
    .types           = {
      (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)),
      (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)),
    },
    .variants_8580   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = 0,
    .persist         = CLONE_PERSIST_VOLATILE,
    .fm_per_sid      = false,
    .fm_unverifiable = false,
  },
  .read_type = fpgasid_read_type,
  .set_type  = fpgasid_set_type,
  .save      = NULL, /* Flash save not offered */
  .raw_read  = NULL,
  .raw_write = NULL,
};
