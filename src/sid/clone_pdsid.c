/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_pdsid.c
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
#include <bus.h>
#include <logging.h>
#include <clone_chip.h>
#include <clone_pdsid.h>


/**
 * @brief Enter PDsid config handshake and read the answer at $1e
 * @note Writes 'P' to $1d and 'D' to $1e with 4 cycle gaps, same as
 *       detect_pdsid(). The caller leaves config mode with pdsid_leave().
 *
 * @param uint8_t base
 * @return uint8_t value at $1e, PDSID_ID ('S') on a PDsid
 */
static uint8_t pdsid_enter(uint8_t base)
{
  cycled_write_operation((PDREG_P + base), PDSID_P, 6); /* $1d -> 'P' */
  cycled_delay_operation(4);
  cycled_write_operation((PDREG_D + base), PDSID_D, 6); /* $1e -> 'D' */
  cycled_delay_operation(4);
  return cycled_read_operation((PDREG_D + base), 6);    /* $1e <- 'S' */
}

/**
 * @brief Leave the PDsid config handshake
 *
 * @param uint8_t base
 */
static void pdsid_leave(uint8_t base)
{
  cycled_write_operation((PDREG_P + base), 0x00, 6); /* $1d -> 0x00 */
  return;
}

/**
 * @brief Read the SID type a PDsid runs
 * @note Single SID chip, sid_idx is not used. PDsid has no variants.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx unused
 * @param uint8_t *variant set to 0, may be NULL
 * @return SIDType SID_6581, SID_8580 or SID_UNKNOWN without 'S' answer
 */
static SIDType pdsid_read_type(uint8_t base, uint8_t sid_idx, uint8_t *variant)
{
  (void)sid_idx;
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  uint8_t id = pdsid_enter(base);
  uint8_t raw = cycled_read_operation((PDREG_S + base), 6); /* $1f <- bit 0 */
  pdsid_leave(base);
  if (id != PDSID_ID) return SID_UNKNOWN;
  return ((raw & PDSID_TYPE_8580) ? SID_8580 : SID_6581);
}

/**
 * @brief Set the SID type of a PDsid
 * @note Writes $1f only after the 'S' answer at $1e, never touches
 *       'P' 'A' paddle mode. Volatile or persistent is unknown.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 only
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant 0 only
 * @return CloneStatus
 */
static CloneStatus pdsid_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  if ((sid_idx != 0) || (variant != CLONE_VARIANT_DEFAULT)
      || ((type != SID_6581) && (type != SID_8580))) {
    usERR("PDsid refused: SID %u type %u variant %u\n", sid_idx, (unsigned)type, variant);
    return CLONE_ERR_UNSUPPORTED;
  }
  uint8_t id = pdsid_enter(base);
  if (id != PDSID_ID) {
    pdsid_leave(base);
    usERR("PDsid @ $%02x refused: id $%02x, want $%02x\n", base, id, PDSID_ID);
    return CLONE_ERR_IO;
  }
  uint8_t val = ((type == SID_8580) ? PDSID_TYPE_8580 : PDSID_TYPE_6581);
  cycled_write_operation((PDREG_S + base), val, 6); /* $1f -> 0 or 1 */
  cycled_delay_operation(4);
  pdsid_leave(base);
  /* Let the chip switch before readback, verify on board */
  sleep_ms(PDSID_SET_WAIT_MS);
  usSID("PDsid @ $%02x type set to %u ($1f = %u)\n", base, (unsigned)type, val);
  return CLONE_OK;
}

/**
 * @brief PDsid ops, single SID, 6581 or 8580 via $1d 'P', $1e 'D', $1f type
 */
const CloneOps clone_ops_pdsid = {
  .name = "PDsid",
  .chip = CHIP_PDSID,
  .caps = {
    .sid_mask        = CLONE_SID_BIT(0),
    .types           = { (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)), 0 },
    .variants_8580   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = 0,
    .persist         = CLONE_PERSIST_VOLATILE, /* No source states it, verify on board */
    .fm_per_sid      = false,
    .fm_unverifiable = false,
  },
  .read_type = pdsid_read_type,
  .set_type  = pdsid_set_type,
  .save      = NULL, /* PDsid has no save command */
  .raw_read  = NULL,
  .raw_write = NULL,
};
