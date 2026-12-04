/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_backsid.c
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
#include <clone_backsid.h>


/* Filter type values of register $03 */
#define BACKSID_FILTER_6581  0
#define BACKSID_FILTER_MIXED 1
#define BACKSID_FILTER_8580  2

/* Wait between register select and read, 2 jiffies of 16.8 ms */
#define BACKSID_READ_WAIT_MS 33
/* Reads per filter query, two equal reads in a row are a result */
#define BACKSID_READ_TRIES   4
/* Wait after the commit handshake, tool limit $79 jiffies, verify on board */
#define BACKSID_COMMIT_MS    2000


/**
 * @brief Read the filter type register until two reads agree
 * @note Selects register $03 only, never another register index
 *
 * @param uint8_t base address of the SID
 * @param uint8_t *filter receives 0 = 6581, 1 = MIXED, 2 = 8580
 * @return true when two reads in a row returned the same valid value
 */
static bool backsid_read_filter(uint8_t base, uint8_t *filter)
{
  uint8_t prev = 0xFF;
  for (int i = 0; i < BACKSID_READ_TRIES; i++) {
    cycled_write_operation((BACKSID_REG + base), BACKSID_FLT, 6); /* $1b -> filter register */
    sleep_ms(BACKSID_READ_WAIT_MS);
    uint8_t val = cycled_read_operation((BACKSID_RD + base), 6); /* $1f <- filter type */
    if ((val == prev) && (val <= BACKSID_FILTER_8580)) {
      *filter = val;
      return true;
    }
    prev = val;
  }
  return false;
}

/**
 * @brief Read SID type from the filter type
 * @note The MIXED filter has no SIDType and reports unknown
 *
 * @param uint8_t base address of the SID
 * @param uint8_t sid_idx 0 only
 * @param uint8_t *variant may be NULL, always 0
 * @return SIDType SID_6581, SID_8580 or SID_UNKNOWN
 */
static SIDType backsid_read_type(uint8_t base, uint8_t sid_idx, uint8_t *variant)
{
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  if (sid_idx != 0) return SID_UNKNOWN;
  uint8_t filter;
  if (!backsid_read_filter(base, &filter)) {
    usERR("BackSID @ $%02x filter type read unstable\n", base);
    return SID_UNKNOWN;
  }
  switch (filter) {
    case BACKSID_FILTER_6581: return SID_6581;
    case BACKSID_FILTER_8580: return SID_8580;
    default:                  return SID_UNKNOWN; /* MIXED */
  }
}

/**
 * @brief Set filter type and wait for the chip to commit it
 * @note Sequence $1b = $03, $1c = type, $1d = $B5, $1e = $1D. The chip
 *       stores this value itself, no bus access during commit wait.
 *
 * @param uint8_t base address of the SID
 * @param uint8_t sid_idx 0 only
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant 0 only
 * @return CloneStatus
 */
static CloneStatus backsid_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  if ((sid_idx != 0) || (variant != CLONE_VARIANT_DEFAULT)) return CLONE_ERR_UNSUPPORTED;
  uint8_t filter;
  switch (type) {
    case SID_6581: filter = BACKSID_FILTER_6581; break;
    case SID_8580: filter = BACKSID_FILTER_8580; break;
    default:       return CLONE_ERR_UNSUPPORTED;
  }
  cycled_write_operation((BACKSID_REG + base), BACKSID_FLT, 6); /* $1b -> filter register */
  cycled_write_operation((BACKSID_WR + base), filter, 4);       /* $1c -> filter type */
  cycled_write_operation((BACKSID_HS1 + base), BACKSID_HV1, 6); /* $1d -> $b5 */
  cycled_write_operation((BACKSID_HS2 + base), BACKSID_HV2, 6); /* $1e -> $1d commits */
  sleep_ms(BACKSID_COMMIT_MS);
  usSID("BackSID @ $%02x filter type %u written\n", base, filter);
  return CLONE_OK;
}

/**
 * @brief BackSID ops, single SID, filter type 6581 or 8580 via register $03
 * @note The MIXED filter has no SIDType and is not offered.
 */
const CloneOps clone_ops_backsid = {
  .name = "BackSID",
  .chip = CHIP_BACKSID,
  .caps = {
    .sid_mask        = CLONE_SID_BIT(0),
    .types           = { (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)), 0 },
    .variants_8580   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = 0,
    .persist         = CLONE_PERSIST_AUTO, /* Handshake commits to storage, verify on board */
    .fm_per_sid      = false,
    .fm_unverifiable = false,
  },
  .read_type = backsid_read_type,
  .set_type  = backsid_set_type,
  .save      = NULL, /* Handshake write is the save */
  .raw_read  = NULL,
  .raw_write = NULL,
};
