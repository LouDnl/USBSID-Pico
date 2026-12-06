/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_chip.h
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

/**
 * @brief Common layer for clone SID chip configuration
 *
 * Every SID type change of a clone chip passes clone_request_sidtype(),
 * the single gate allowed to change usbsid_config socket SID types for a
 * request or sync. The gate refuses real and unknown chips, re-probes
 * chip, checks capability table, verifies chip readback and only
 * then touches board config. A board config save after a change runs
 * through clone_guard_before_save() only.
 *
 * Numbering: socket and SID index are 0 based in this layer, the wire
 * commands (CLONE_SET_SIDTYPE, CLONE_SYNC, CLONE_CAPS) are 1 based.
 *
 * Safety checks are runtime guards that log and return a CloneStatus.
 * The build defines NDEBUG, assert() is a no-op and is not used.
 */

#ifndef _USBSID_SID_CLONE_CHIP_H_
#define _USBSID_SID_CLONE_CHIP_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Default includes */
#include <stdint.h>
#include <stdbool.h>

/* Project includes, SIDType, ChipType, CloneStatus and ClonePersist */
#include <usbsid_constants.h>


/* Number of SIDs a single socket can hold */
#define CLONE_MAX_SIDS 2

/* Number of sockets on the board */
#define CLONE_MAX_SOCKETS 2

/* SID type bit for CloneCaps.types and the CLONE_CAPS type mask */
#define CLONE_TYPE_BIT(t) ((uint8_t)(1u << (unsigned)(t)))

/* SID index bit for CloneCaps.sid_mask */
#define CLONE_SID_BIT(i)  ((uint8_t)(1u << (unsigned)(i)))

/* Variant bit for the CloneCaps variant masks */
#define CLONE_VARIANT_BIT(v) ((uint8_t)(1u << (unsigned)(v)))

/**
 * @brief Clone chip variants, the byte after SID type
 *
 * Variant values are per SID type, the same number means another model
 * for another type. 0 is chip default for the requested type.
 *
 *  Chip      Type   Variant  Model
 *  any       any    0        chip default for the type
 *  SIDEmu    6581   1        R2
 *  SIDEmu    6581   2        R3
 *  SIDEmu    6581   3        R4
 *  SIDEmu    6581   4        R4AR
 *  SIDEmu    8580   1        R5
 *  SIDEmu    both   5        custom model 1, core type from its flags
 *  SIDEmu    both   6        custom model 2, core type from its flags
 *  SIDEmu    both   7        custom model 3, core type from its flags
 *  SIDKick   8580   1        8580 with DigiBoost
 *
 * The SIDType enum stays as is, variants never add SID types.
 */
typedef enum CloneVariant
{
  CLONE_VARIANT_DEFAULT          = 0,  /* Chip default for the type */
  CLONE_VARIANT_SIDEMU_R2        = 1,  /* SID_6581 */
  CLONE_VARIANT_SIDEMU_R3        = 2,  /* SID_6581 */
  CLONE_VARIANT_SIDEMU_R4        = 3,  /* SID_6581 */
  CLONE_VARIANT_SIDEMU_R4AR      = 4,  /* SID_6581 */
  CLONE_VARIANT_SIDEMU_R5        = 1,  /* SID_8580 */
  CLONE_VARIANT_SIDEMU_CUSTOM1   = 5,  /* SID_6581 or SID_8580, from custom flags */
  CLONE_VARIANT_SIDEMU_CUSTOM2   = 6,  /* SID_6581 or SID_8580, from custom flags */
  CLONE_VARIANT_SIDEMU_CUSTOM3   = 7,  /* SID_6581 or SID_8580, from custom flags */
  CLONE_VARIANT_SKPICO_DIGIBOOST = 1,  /* SID_8580 */
  CLONE_VARIANT_MAX              = 7,  /* Highest variant value */
} CloneVariant;

/**
 * @brief Capabilities of a clone chip for SID type changes
 */
typedef struct CloneCaps
{
  uint8_t      sid_mask;                /* CLONE_SID_BIT per supported SID index */
  uint8_t      types[CLONE_MAX_SIDS];   /* CLONE_TYPE_BIT mask per SID index */
  uint8_t      variants_8580;           /* CLONE_VARIANT_BIT mask for SID_8580 */
  uint8_t      variants_6581;           /* CLONE_VARIANT_BIT mask for SID_6581 */
  uint8_t      variants_fmopl;          /* CLONE_VARIANT_BIT mask for SID_FMOPL */
  ClonePersist persist;                 /* Persistence of a type change */
  bool         fm_per_sid;              /* FMOpl is selected per SID index */
  bool         fm_unverifiable;         /* FMOpl change has no readback */
  bool         blind;                   /* No probe and no readback, board config is the source */
} CloneCaps;

/**
 * @brief Clone chip operations
 *
 * All function pointers are optional, NULL means unsupported.
 * Modules keep their functions static, callers use clone_ops_*
 * wrappers below, which check the socket chip type at entry.
 *
 * Addresses: `base` of read_type, set_type, raw_read and raw_write is
 * the configured address of a target SID slot, `sid_idx` selects one
 * SID inside its socket. `base` of save is the socket's
 * first SID address. clone_chip_base() returns first SID address of the
 * socket that owns a slot address.
 *
 * Functions run on core 0 inside bus_heavy_op_begin()/_end(), enter and
 * leave the chip config mode themselves and include all required waits.
 *
 * A blind module (caps.blind) cannot be probed or read back: the gate
 * skips probe and readback and reports the change as unverified, and
 * clone_push_blind_types() sends its board config SID types at boot.
 *
 * read_type returns SID_UNKNOWN for a failed or invalid read and SID_NA
 * when the chip answered and its SID holds no SID type. SID_NA requires
 * restore. A module with restore writes nothing when set_type fails,
 * restore puts back raw config of the last successful set_type.
 */
typedef struct CloneOps
{
  const char *name;  /* Chip name for logging */
  ChipType    chip;  /* Chip type this table belongs to */
  CloneCaps   caps;  /* Capabilities */
  /* Read SID type the chip reports, variant may be NULL */
  SIDType     (*read_type)(uint8_t base, uint8_t sid_idx, uint8_t *variant);
  /* Set SID type, live and volatile where the chip allows it */
  CloneStatus (*set_type)(uint8_t base, uint8_t sid_idx, SIDType type, uint8_t variant);
  /* Run the chip save sequence */
  CloneStatus (*save)(uint8_t base);
  /* Read raw config bytes, config tool passthrough */
  CloneStatus (*raw_read)(uint8_t base, uint8_t offset, uint8_t *buf, uint8_t len);
  /* Write raw config bytes, config tool passthrough */
  CloneStatus (*raw_write)(uint8_t base, uint8_t offset, const uint8_t *buf, uint8_t len);
  /* Put back raw config from before the last successful set_type */
  CloneStatus (*restore)(uint8_t base, uint8_t sid_idx);
} CloneOps;

/**
 * @brief Result of a SID type request
 *
 * type holds SID type in the board config after a call.
 * persisted is true when a change survives a power cycle: the chip
 * stored it and board config was saved.
 */
typedef struct CloneResult
{
  CloneStatus status;   /* Result status */
  SIDType     type;     /* SID type in board config after the call */
  uint8_t     variant;  /* Variant applied, 0 when unknown or default */
  bool        persisted;/* Chip and board config both stored the change */
} CloneResult;


/* Functions from clone_chip.c */
const CloneOps *clone_ops_for(ChipType chip);
bool            clone_variant_allowed(const CloneCaps *caps, SIDType type, uint8_t variant);
uint8_t         clone_chip_base(uint8_t sid_base);
CloneStatus     clone_ops_set_type(uint8_t socket, uint8_t sid_idx, SIDType type, uint8_t variant);
SIDType         clone_ops_read_type(uint8_t socket, uint8_t sid_idx, uint8_t *variant);
CloneStatus     clone_ops_save(uint8_t socket);
CloneStatus     clone_ops_raw_read(uint8_t socket, uint8_t sid_idx, uint8_t offset, uint8_t *buf, uint8_t len);
CloneStatus     clone_ops_raw_write(uint8_t socket, uint8_t sid_idx, uint8_t offset, const uint8_t *buf, uint8_t len);
CloneStatus     clone_request_sidtype(uint8_t socket, uint8_t sid_in_socket, SIDType type, uint8_t variant, CloneResult *out);
CloneStatus     clone_sync_socket(uint8_t socket, CloneResult out[CLONE_MAX_SIDS]);
CloneStatus     clone_guard_before_save(void);
void            clone_push_blind_types(void);
CloneStatus     clone_get_caps(uint8_t socket, uint8_t sid_idx, uint8_t reply[USBSID_CLONE_CAPS_LEN]);
bool            clone_saved_types(uint8_t chiptype[CLONE_MAX_SOCKETS], uint8_t type[CLONE_MAX_SOCKETS][CLONE_MAX_SIDS]);
void            clone_skpico_line_store(uint8_t chip_base, bool is_u64);
bool            clone_skpico_dualsid(uint8_t chip_base);

/* Functions from config.c */
bool            clone_cmd_busy(void);


#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_SID_CLONE_CHIP_H_ */
