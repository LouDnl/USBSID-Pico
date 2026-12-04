/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_armsid.c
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
#include <clone_armsid.h>


/**
 * @brief Enter ARM(2)SID config mode with 'S' 'I' 'D' at $1d $1e $1f
 *
 * @param uint8_t base
 * @param uint32_t wait_ms settle time after the last write
 */
static void armsid_enter(uint8_t base, uint32_t wait_ms)
{
  cycled_write_operation((ARMSID_W1 + base), ARMSID_S, 6); /* $1d -> 'S' */
  cycled_write_operation((ARMSID_W2 + base), ARMSID_I, 6); /* $1e -> 'I' */
  cycled_write_operation((ARMSID_W3 + base), ARMSID_D, 6); /* $1f -> 'D' */
  sleep_ms(wait_ms);
  return;
}

/**
 * @brief Leave ARM(2)SID config mode
 *
 * @param uint8_t base
 */
static void armsid_leave(uint8_t base)
{
  cycled_write_operation((ARMSID_W1 + base), 0x00, 6); /* $1d -> 0x00 */
  return;
}

/**
 * @brief Read the SID type an ARMSID or ARM2SID channel runs
 * @note Query 'F' 'I', answer '6' or '8' at $1b. An ARM2SID channel
 *       answers at its own address, base selects the channel.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx unused, base selects the channel
 * @param uint8_t *variant set to 0, may be NULL
 * @return SIDType SID_6581, SID_8580 or SID_UNKNOWN
 */
static SIDType armsid_read_type(uint8_t base, uint8_t sid_idx, uint8_t *variant)
{
  (void)sid_idx;
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  armsid_enter(base, ARMSID_QRY_WAIT_MS);
  cycled_write_operation((ARMSID_W3 + base), ARMSID_F, 6); /* $1f -> 'F' */
  cycled_write_operation((ARMSID_W2 + base), ARMSID_I, 6); /* $1e -> 'I' */
  sleep_ms(ARMSID_QRY_WAIT_MS);
  uint8_t chip = cycled_read_operation((ARMSID_R1 + base), 4); /* $1b <- '6' or '8' */
  armsid_leave(base);
  return ((chip == ARMSID_MODE_6581) ? SID_6581
        : (chip == ARMSID_MODE_8580) ? SID_8580 : SID_UNKNOWN);
}

/**
 * @brief Set the SID type of an ARMSID or ARM2SID channel
 * @note Write order: argument to $1f, then command 'E' to $1e.
 *       Vendor tester sends every command this way, 1541Ultimate-II
 *       sends its filter and save commands this way: $1e write
 *       triggers command. 1541Ultimate-II sends mode itself as
 *       $1d 'S', $1e 'E', $1f mode. Which order the chip needs is open,
 *       verify on board. Gate readback catches a mode the chip did
 *       not take. The change stays in chip RAM, flash save $CF is not
 *       sent.
 *
 * @param uint8_t base address of a SID slot, selects the ARM2SID channel
 * @param uint8_t sid_idx SID index, checked against the chip caps
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant 0 only
 * @param uint8_t max_sid highest SID index of the chip
 * @param const char *name chip name for logging
 * @return CloneStatus
 */
static CloneStatus armsid_set_mode(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant,
  uint8_t max_sid, const char *name)
{
  if ((sid_idx > max_sid) || (variant != CLONE_VARIANT_DEFAULT)
      || ((type != SID_6581) && (type != SID_8580))) {
    usERR("%s refused: SID %u type %u variant %u\n", name, sid_idx, (unsigned)type, variant);
    return CLONE_ERR_UNSUPPORTED;
  }
  armsid_enter(base, ARMSID_CFG_WAIT_MS);
  /* Require 'N' 'O' at $1b $1c, a real SID cannot answer */
  uint8_t id1 = cycled_read_operation((ARMSID_R1 + base), 4); /* $1b <- 'N' */
  uint8_t id2 = cycled_read_operation((ARMSID_R2 + base), 4); /* $1c <- 'O' */
  if ((id1 != ARMSID_ID1) || (id2 != ARMSID_ID2)) {
    armsid_leave(base);
    usERR("%s @ $%02x refused: id $%02x $%02x, want $%02x $%02x\n",
      name, base, id1, id2, ARMSID_ID1, ARMSID_ID2);
    return CLONE_ERR_IO;
  }
  uint8_t mode = ((type == SID_8580) ? ARMSID_MODE_8580 : ARMSID_MODE_6581);
  cycled_write_operation((ARMSID_W3 + base), mode, 6);     /* $1f -> '6' or '8' */
  cycled_write_operation((ARMSID_W2 + base), ARMSID_E, 6); /* $1e -> 'E' */
  sleep_ms(ARMSID_SET_WAIT_MS);
  armsid_leave(base);
  usSID("%s @ $%02x mode set to '%c'\n", name, base, mode);
  return CLONE_OK;
}

/**
 * @brief Set the SID type of an ARMSID, single SID
 *
 * @param uint8_t base
 * @param uint8_t sid_idx 0 only
 * @param SIDType type
 * @param uint8_t variant
 * @return CloneStatus
 */
static CloneStatus armsid_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  return armsid_set_mode(base, sid_idx, type, variant, 0, "ARMSID");
}

/**
 * @brief Set the SID type of one ARM2SID channel
 * @note SID index 0 and 1 use their own slot address, verify on board
 *       whether the right channel takes its own mode
 *
 * @param uint8_t base
 * @param uint8_t sid_idx 0 or 1
 * @param SIDType type
 * @param uint8_t variant
 * @return CloneStatus
 */
static CloneStatus arm2sid_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  return armsid_set_mode(base, sid_idx, type, variant, 1, "ARM2SID");
}

/**
 * @brief ARMSID ops, single SID, 6581 or 8580 via config mode $1f mode, $1e 'E'
 * @note No save op: RAM save $C0 does not survive a power cycle and flash
 *       save $CF is not offered (flash wear, unverified)
 */
const CloneOps clone_ops_armsid = {
  .name = "ARMSID",
  .chip = CHIP_ARMSID,
  .caps = {
    .sid_mask        = CLONE_SID_BIT(0),
    .types           = { (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)), 0 },
    .variants_8580   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = 0,
    .persist         = CLONE_PERSIST_VOLATILE, /* Mode write stays in RAM, verify on board */
    .fm_per_sid      = false,
    .fm_unverifiable = false,
  },
  .read_type = armsid_read_type,
  .set_type  = armsid_set_type,
  .save      = NULL, /* Flash save $CF not offered */
  .raw_read  = NULL,
  .raw_write = NULL,
};

/**
 * @brief ARM2SID ops, left and right channel answer at their own address
 * @note Same commands as ARMSID, sent at the channel's slot address.
 *       No save op, same as ARMSID.
 */
const CloneOps clone_ops_arm2sid = {
  .name = "ARM2SID",
  .chip = CHIP_ARM2SID,
  .caps = {
    .sid_mask        = (CLONE_SID_BIT(0) | CLONE_SID_BIT(1)), /* Type per channel, verify on board */
    .types           = {
      (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)),
      (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)),
    },
    .variants_8580   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = 0, /* FM is the SFX memory map mode, not a SID type */
    .persist         = CLONE_PERSIST_VOLATILE, /* Mode write stays in RAM, verify on board */
    .fm_per_sid      = false,
    .fm_unverifiable = false,
  },
  .read_type = armsid_read_type,
  .set_type  = arm2sid_set_type,
  .save      = NULL, /* Flash save $CF not offered */
  .raw_read  = NULL,
  .raw_write = NULL,
};
