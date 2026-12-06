/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_tesid.c
 * This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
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
#include <clone_tesid.h>


/**
 * @brief Set the TESID SID type
 * @note Write only, R2 gives no answer to verify
 *
 * @param uint8_t base address of the SID
 * @param uint8_t sid_idx 0 only
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant 0 only
 * @return CloneStatus
 */
static CloneStatus tesid_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  if ((sid_idx != 0) || (variant != CLONE_VARIANT_DEFAULT)) return CLONE_ERR_UNSUPPORTED;
  uint8_t model;
  switch (type) {
    case SID_6581: model = TESID_6581; break;
    case SID_8580: model = TESID_8580; break;
    default:       return CLONE_ERR_UNSUPPORTED;
  }
  cycled_write_operation((TESID_REG3 + base), 0x00, 6);    /* $1d -> $00 resets config state */
  cycled_write_operation((TESID_REG1 + base), TESID_D, 6); /* $1f -> 'D' */
  cycled_write_operation((TESID_REG2 + base), TESID_I, 6); /* $1e -> 'I' */
  cycled_write_operation((TESID_REG3 + base), TESID_S, 6); /* $1d -> 'S' */
  cycled_write_operation((TESID_REG1 + base), model, 6);   /* $1f -> '6' or '8' */
  cycled_write_operation((TESID_REG2 + base), TESID_E, 6); /* $1e -> 'E' */
  cycled_write_operation((TESID_REG3 + base), 0x00, 6);    /* $1d -> $00 ends config mode */
  usSID("TESID @ $%02x set to %s\n", base, sid_type_name(type));
  return CLONE_OK;
}

/**
 * @brief TESID ops, single SID, 6581 or 8580
 * @note R2 is blind: no read_type, the type is lost at power off
 *       and pushed from board config at boot
 */
const CloneOps clone_ops_tesid = {
  .name = "TESID",
  .chip = CHIP_TESID,
  .caps = {
    .sid_mask        = CLONE_SID_BIT(0),
    .types           = { (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)), 0 },
    .variants_8580   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_6581   = CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT),
    .variants_fmopl  = 0,
    .persist         = CLONE_PERSIST_VOLATILE, /* Survives /RES, powers up as 8580 */
    .fm_per_sid      = false,
    .fm_unverifiable = false,
    .blind           = true,  /* R2: no probe and no readback */
  },
  .read_type = NULL, /* R2 has no readback */
  .set_type  = tesid_set_type,
  .save      = NULL,
  .raw_read  = NULL,
  .raw_write = NULL,
};
