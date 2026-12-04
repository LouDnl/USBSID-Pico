/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_sidemu.c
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
#include <clone_sidemu.h>


/* Check that custom model bits equal their variant values */
_Static_assert(SIDEMU_MODEL_CUSTOM1 == CLONE_VARIANT_SIDEMU_CUSTOM1, "custom 1 model and variant differ");
_Static_assert(SIDEMU_MODEL_CUSTOM2 == CLONE_VARIANT_SIDEMU_CUSTOM2, "custom 2 model and variant differ");
_Static_assert(SIDEMU_MODEL_CUSTOM3 == CLONE_VARIANT_SIDEMU_CUSTOM3, "custom 3 model and variant differ");
_Static_assert((SIDEMU_MODEL_R2 + 1) == CLONE_VARIANT_SIDEMU_R2, "R2 model and variant differ by 1");
_Static_assert((SIDEMU_MODEL_R4AR + 1) == CLONE_VARIANT_SIDEMU_R4AR, "R4AR model and variant differ by 1");


/**
 * @brief Wait one SIDemu_WaitState between config accesses
 */
static void sidemu_wait(void)
{
  clockcycle_delay(SIDEMU_WAIT_CYCLES);
  return;
}

/**
 * @brief Enable SIDEmu config mode, $1e <- 66, 69
 *
 * @param uint8_t base
 */
static void sidemu_enter(uint8_t base)
{
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), SIDEMU_CMD_1, 6); /* $1e -> #66 */
  sidemu_wait();
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), SIDEMU_CMD_2, 6); /* $1e -> #69 */
  sidemu_wait();
  return;
}

/**
 * @brief Disable SIDEmu config mode, $1e <- 66, 96
 *
 * @param uint8_t base
 */
static void sidemu_leave(uint8_t base)
{
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), SIDEMU_CMD_1, 6); /* $1e -> #66 */
  sidemu_wait();
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), SIDEMU_CMD_3, 6); /* $1e -> #96 */
  sidemu_wait();
  return;
}

/**
 * @brief Read one config byte, SIDemu_ConfigRead
 * @note Runs inside config mode
 *
 * @param uint8_t base
 * @param uint8_t offs config offset
 * @return uint8_t
 */
static uint8_t sidemu_cfg_read(uint8_t base, uint8_t offs)
{
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), offs, 6); /* $1e -> offset */
  sidemu_wait();
  uint8_t val = cycled_read_operation((SIDEMU_CFG_DATA + base), 6); /* $1f <- value */
  sidemu_wait();
  return val;
}

/**
 * @brief Write one config byte, SIDemu_ConfigWrite
 * @note Runs inside config mode, selects offset again before the data
 *
 * @param uint8_t base
 * @param uint8_t offs config offset or SIDEMU_OFFS_CMD
 * @param uint8_t val
 */
static void sidemu_cfg_write(uint8_t base, uint8_t offs, uint8_t val)
{
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), offs, 6); /* $1e -> offset */
  sidemu_wait();
  cycled_write_operation((SIDEMU_CFG_DATA + base), val, 6);    /* $1f -> value */
  sidemu_wait();
  return;
}

/**
 * @brief Check the first ID char, a real SID cannot answer 'S'
 * @note Runs inside config mode, same read as detect_sidemu()
 *
 * @param uint8_t base
 * @return true when the chip answers SIDEMU_ID_FIRST
 */
static bool sidemu_id_ok(uint8_t base)
{
  cycled_write_operation((SIDEMU_CFG_OFFSET + base), SIDEMU_OFFS_ID, 6); /* $1e -> $fe */
  sidemu_wait();
  cycled_write_operation((SIDEMU_CFG_DATA + base), 0x00, 6);           /* $1f -> char 0 */
  sidemu_wait();
  uint8_t id = cycled_read_operation((SIDEMU_CFG_DATA + base), 6);     /* $1f <- 'S' */
  sidemu_wait();
  return (id == SIDEMU_ID_FIRST);
}

/**
 * @brief Return config offset of the flags of a custom model
 *
 * @param uint8_t model SIDEMU_MODEL_CUSTOM1 to SIDEMU_MODEL_CUSTOM3
 * @return uint8_t
 */
static uint8_t sidemu_custom_offs(uint8_t model)
{
  return (uint8_t)(SIDEMU_OFFS_CUSTOM1_FLAG + ((model - SIDEMU_MODEL_CUSTOM1) * SIDEMU_CUSTOM_STRIDE));
}

/**
 * @brief Map a SIDEmu model to SID type and variant
 *
 * @param uint8_t model model bits 0..2 of the mixer flags
 * @param uint8_t custom_flags flags of the custom model, unused otherwise
 * @param uint8_t *variant CloneVariant of the model, may be NULL
 * @return SIDType SID_6581 or SID_8580
 */
static SIDType sidemu_model_type(uint8_t model, uint8_t custom_flags, uint8_t *variant)
{
  uint8_t v;
  SIDType type;
  if (model <= SIDEMU_MODEL_R4AR) {
    v = (uint8_t)(CLONE_VARIANT_SIDEMU_R2 + model);
    type = SID_6581;
  } else if (model == SIDEMU_MODEL_R5) {
    v = CLONE_VARIANT_SIDEMU_R5;
    type = SID_8580;
  } else {
    v = model; /* Reuse the custom model bits as variant values */
    type = ((custom_flags & SIDEMU_CUSTOM_8580_CORE) ? SID_8580 : SID_6581);
  }
  if (variant != NULL) *variant = v;
  return type;
}

/**
 * @brief Read the model of a SIDEmu with its config mode open
 *
 * @param uint8_t base
 * @param uint8_t *mixer mixer flags byte, may be NULL
 * @param uint8_t *variant CloneVariant of the model, may be NULL
 * @return SIDType SID_6581 or SID_8580
 */
static SIDType sidemu_read_model(uint8_t base, uint8_t *mixer, uint8_t *variant)
{
  uint8_t flags = sidemu_cfg_read(base, SIDEMU_OFFS_MIXER_FLAGS);
  uint8_t model = (flags & SIDEMU_MODEL_MASK);
  uint8_t custom = 0;
  if (model >= SIDEMU_MODEL_CUSTOM1) {
    custom = sidemu_cfg_read(base, sidemu_custom_offs(model));
  }
  if (mixer != NULL) *mixer = flags;
  return sidemu_model_type(model, custom, variant);
}

/**
 * @brief Read the SID type and model of a SIDEmu
 * @note Single SID chip, sid_idx is not used. Variant reports
 *       model: 6581 R2 to R4AR = 1 to 4, 8580 R5 = 1, custom 1 to 3 =
 *       5 to 7 with type from the custom 8580 core flag.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx unused
 * @param uint8_t *variant CloneVariant of the model, may be NULL
 * @return SIDType SID_6581, SID_8580 or SID_UNKNOWN without ID answer
 */
static SIDType sidemu_read_type(uint8_t base, uint8_t sid_idx, uint8_t *variant)
{
  (void)sid_idx;
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  SIDType type = SID_UNKNOWN;
  sidemu_enter(base);
  if (sidemu_id_ok(base)) {
    type = sidemu_read_model(base, NULL, variant);
  }
  sidemu_leave(base);
  return type;
}

/**
 * @brief Pick the model bits for a requested type and variant
 * @note Runs inside config mode. Variant 0 keeps its running model when
 *       it already is of the requested type, else R2 for 6581 and R5 for
 *       8580. Custom models are never changed, they pass only when
 *       enabled and their 8580 core flag matches the type.
 *
 * @param uint8_t base
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant
 * @param uint8_t cur_model running model bits
 * @param SIDType cur_type type of the running model
 * @param uint8_t *model model bits to write
 * @return CloneStatus
 */
static CloneStatus sidemu_pick_model(uint8_t base, SIDType type, uint8_t variant,
  uint8_t cur_model, SIDType cur_type, uint8_t *model)
{
  if (variant == CLONE_VARIANT_DEFAULT) {
    *model = ((cur_type == type) ? cur_model
           : (type == SID_8580) ? SIDEMU_MODEL_R5 : SIDEMU_MODEL_R2);
    return CLONE_OK;
  }
  if ((type == SID_6581) && (variant >= CLONE_VARIANT_SIDEMU_R2) && (variant <= CLONE_VARIANT_SIDEMU_R4AR)) {
    *model = (uint8_t)(SIDEMU_MODEL_R2 + (variant - CLONE_VARIANT_SIDEMU_R2));
    return CLONE_OK;
  }
  if ((type == SID_8580) && (variant == CLONE_VARIANT_SIDEMU_R5)) {
    *model = SIDEMU_MODEL_R5;
    return CLONE_OK;
  }
  if ((variant >= CLONE_VARIANT_SIDEMU_CUSTOM1) && (variant <= CLONE_VARIANT_SIDEMU_CUSTOM3)) {
    uint8_t custom = sidemu_cfg_read(base, sidemu_custom_offs(variant));
    SIDType core = ((custom & SIDEMU_CUSTOM_8580_CORE) ? SID_8580 : SID_6581);
    if (!(custom & SIDEMU_CUSTOM_ENABLED) || (core != type)) {
      usERR("SIDEmu @ $%02x refused: custom %u flags $%02x do not give type %u\n",
        base, (unsigned)(variant - CLONE_VARIANT_SIDEMU_CUSTOM1 + 1), custom, (unsigned)type);
      return CLONE_ERR_UNSUPPORTED;
    }
    *model = variant;
    return CLONE_OK;
  }
  usERR("SIDEmu @ $%02x refused: no variant %u for type %u\n", base, variant, (unsigned)type);
  return CLONE_ERR_UNSUPPORTED;
}

/**
 * @brief Set the SID type and model of a SIDEmu
 * @note Read-modify-write of mixer flags: keeps osc, EXT IN and
 *       filter bits 3..7, sets the model bits 0..2. Live in chip RAM
 *       until the save command. Sends no filter coefficient recompute,
 *       verify on board whether the model takes effect without it.
 *
 * @param uint8_t base address of the SID slot
 * @param uint8_t sid_idx 0 only
 * @param SIDType type SID_6581 or SID_8580
 * @param uint8_t variant CloneVariant, 0 = chip default for the type
 * @return CloneStatus
 */
static CloneStatus sidemu_set_type(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  if ((sid_idx != 0) || (variant > CLONE_VARIANT_MAX)
      || ((type != SID_6581) && (type != SID_8580))) {
    usERR("SIDEmu refused: SID %u type %u variant %u\n", sid_idx, (unsigned)type, variant);
    return CLONE_ERR_UNSUPPORTED;
  }
  sidemu_enter(base);
  CloneStatus st = CLONE_OK;
  uint8_t mixer = 0;
  uint8_t cur_variant = CLONE_VARIANT_DEFAULT;
  uint8_t model = 0;
  if (!sidemu_id_ok(base)) {
    usERR("SIDEmu @ $%02x refused: no ID answer\n", base);
    st = CLONE_ERR_IO;
  }
  if (st == CLONE_OK) {
    SIDType cur_type = sidemu_read_model(base, &mixer, &cur_variant);
    st = sidemu_pick_model(base, type, variant, (mixer & SIDEMU_MODEL_MASK), cur_type, &model);
  }
  if ((st == CLONE_OK) && ((mixer & SIDEMU_MODEL_MASK) != model)) {
    uint8_t val = (uint8_t)((mixer & (uint8_t)~SIDEMU_MODEL_MASK) | model);
    sidemu_cfg_write(base, SIDEMU_OFFS_MIXER_FLAGS, val);
    usSID("SIDEmu @ $%02x mixer flags $%02x -> $%02x\n", base, mixer, val);
  }
  sidemu_leave(base);
  return st;
}

/**
 * @brief Save the SIDEmu config, command $ff at offset $ff
 * @note Protocol waits one SIDemu_WaitState after command,
 *       extra settle time covers the store, verify on board
 *
 * @param uint8_t base address of the socket's first SID
 * @return CloneStatus
 */
static CloneStatus sidemu_save(uint8_t base)
{
  sidemu_enter(base);
  CloneStatus st = CLONE_OK;
  if (sidemu_id_ok(base)) {
    sidemu_cfg_write(base, SIDEMU_OFFS_CMD, SIDEMU_CMD_SAVE_CONFIG); /* $ff -> $ff */
    sleep_ms(SIDEMU_SAVE_WAIT_MS);
    usSID("SIDEmu @ $%02x config saved\n", base);
  } else {
    usERR("SIDEmu @ $%02x save refused: no ID answer\n", base);
    st = CLONE_ERR_IO;
  }
  sidemu_leave(base);
  return st;
}


/* SIDEmu 6581 variants: default, R2, R3, R4, R4AR and custom 1 to 3 */
#define SIDEMU_VARIANTS_6581 (CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT)    \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_R2)                            \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_R3)                            \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_R4)                            \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_R4AR)                          \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_CUSTOM1)                       \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_CUSTOM2)                       \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_CUSTOM3))

/* SIDEmu 8580 variants: default, R5 and custom 1 to 3 */
#define SIDEMU_VARIANTS_8580 (CLONE_VARIANT_BIT(CLONE_VARIANT_DEFAULT)    \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_R5)                            \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_CUSTOM1)                       \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_CUSTOM2)                       \
  | CLONE_VARIANT_BIT(CLONE_VARIANT_SIDEMU_CUSTOM3))

/**
 * @brief SIDEmu ops, single SID, model in mixer flags bits 0..2
 * @note A custom model matches the requested type only when its 8580
 *       core flag agrees, readback decides.
 */
const CloneOps clone_ops_sidemu = {
  .name = "SIDEmu",
  .chip = CHIP_SIDEMU,
  .caps = {
    .sid_mask        = CLONE_SID_BIT(0), /* No second SID in the protocol, verify on board */
    .types           = { (CLONE_TYPE_BIT(SID_6581) | CLONE_TYPE_BIT(SID_8580)), 0 },
    .variants_8580   = SIDEMU_VARIANTS_8580,
    .variants_6581   = SIDEMU_VARIANTS_6581,
    .variants_fmopl  = 0,
    .persist         = CLONE_PERSIST_EXPLICIT, /* Live RAM until save command $ff, verify on board */
    .fm_per_sid      = false,
    .fm_unverifiable = false,
  },
  .read_type = sidemu_read_type,
  .set_type  = sidemu_set_type,
  .save      = sidemu_save,
  .raw_read  = NULL,
  .raw_write = NULL,
};
