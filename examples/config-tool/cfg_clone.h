/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone.h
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
 * Clone chip options of cfg_usbsid: --clone-caps, --clone-set-type,
 * --clone-sync, --clone-keys, --clone-get, --clone-set and the modifiers
 * --clone-dry-run and --clone-chip. This header must not include
 * cfg_usbsid.h, that header defines globals.
 */

#ifndef _CFG_CLONE_H_
#define _CFG_CLONE_H_
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "usbsid_protocol.h"
#include "USBSIDInterface.h"

#ifdef __cplusplus
  extern "C" {
#endif

/* SIDType values used on the wire by CLONE_SET_SIDTYPE and READ_SOCKETCFG */
#define CFG_CLONE_TYPE_NA       1  /* Slot without SID, READ_SOCKETCFG only */
#define CFG_CLONE_TYPE_8580     2
#define CFG_CLONE_TYPE_6581     3
#define CFG_CLONE_TYPE_FMOPL    4

/* Highest variant number the firmware knows */
#define CFG_CLONE_VARIANT_MAX   7

/* Returned by cfg_clone_opt() for an option that is not a clone option */
#define CFG_CLONE_NOT_OPT      -1

/* Exit codes of the clone options */
#define CFG_CLONE_EXIT_OK       0  /* Done */
#define CFG_CLONE_EXIT_FAIL     1  /* Firmware status not OK or transport failure */
#define CFG_CLONE_EXIT_REFUSED  2  /* Refused by the host or bad argument, nothing sent */

/* Text for a transport failure or timeout of a clone command */
#define CFG_CLONE_TRANSPORT_TEXT "firmware lacks clone commands or no reply"

/* Status byte of a CLONE_SYNC reply for a socket that was not selected */
#define CFG_CLONE_SYNC_NOT_SELECTED 0xFF

/* Pure helpers, no device access */

/** Return the text of a CloneStatus, never NULL */
const char * cfg_clone_status_text(uint8_t status);
/** Return the name of a ChipType, never NULL */
const char * cfg_clone_chip_name(uint8_t chip);
/** Return the name of a SIDType (6581, 8580, FMOpl), never NULL */
const char * cfg_clone_type_name(uint8_t type);
/** Return the name of a variant of a chip and type, "default" for 0, NULL when unnamed */
const char * cfg_clone_variant_name(uint8_t chip, uint8_t type, uint8_t variant);
/** Return the text of a ClonePersist, never NULL */
const char * cfg_clone_persist_text(uint8_t persistence);
/** Parse 6581, 8580, fmopl (any case) or 3, 2, 4 into a SIDType, 0 or -1 */
int cfg_clone_parse_type(const char *str, uint8_t *type);
/** Parse a variant number 0..7 or name for a type,
 *  0, -1 unknown or -2 name does not fit the type */
int cfg_clone_parse_variant(const char *str, uint8_t type, uint8_t *variant);
/** Parse a socket or SID number 1 or 2, 0 or -1 */
int cfg_clone_parse_slot(const char *str, int *slot);
/** Parse a socket mask 0..3 (decimal, 0x hex), 0 or -1 */
int cfg_clone_parse_mask(const char *str, uint8_t *mask);
/** Format a CLONE_CAPS reply as text lines, returns the length that would be written */
int cfg_clone_format_caps(char *buf, size_t len, int socket, int sid, const USBSIDclonecaps *caps);
/** Format a CLONE_SET_SIDTYPE reply as text lines, persistence is
 * the chip ClonePersist, returns length that would be written */
int cfg_clone_format_set(char *buf, size_t len, int socket, int sid, uint8_t chip, uint8_t persistence,
                         const USBSIDcloneresult *res);
/** Format a CLONE_SYNC reply as text lines, returns the length that would be written */
int cfg_clone_format_sync(char *buf, size_t len, const uint8_t status[USBSID_CLONE_REPLY_LEN]);
/** Return the SIDs of a READ_SOCKETCFG reply that exist, bit n = CLONE_SYNC reply byte n */
uint8_t cfg_clone_sync_present(const uint8_t sockcfg[USBSID_SOCKETCONFIG_LEN]);
/** Return 1 when a CLONE_SYNC reply holds no OK status or a failure. A status of a SID
 * missing from present is no failure */
int cfg_clone_sync_failed(const uint8_t status[USBSID_CLONE_REPLY_LEN], uint8_t present);

/* Device actions, the handle is passed in. Return a CFG_CLONE_EXIT_* code */

/** Print the caps of one SID or, with socket or sid 0, all matching SIDs */
int cfg_clone_caps(USBSIDitf us, int socket, int sid);
/** Set the SID type of a clone chip, socket and sid are 1 or 2 */
int cfg_clone_set_type(USBSIDitf us, int socket, int sid, uint8_t type, uint8_t variant);
/** Save the clone chip types, mask bit 0 socket 1, bit 1 socket 2, 0 = both */
int cfg_clone_sync(USBSIDitf us, uint8_t mask);

/**
 * @brief: Run the clone options that need no board: --clone-keys and dry runs.
 *
 * Handles the whole argument list when every option in it is a clone option
 * that sends nothing (a dry run of a get or set needs --clone-chip).
 *
 * @param exit_code: Receives a CFG_CLONE_EXIT_* code of a failing option
 * @return: 1 when the run was handled, 0 when a board is needed
 */
int cfg_clone_offline(int argc, char **argv, int *exit_code);
/** Return 1 when the argument is a clone option handled by cfg_clone_opt() */
int cfg_clone_is_opt(const char *arg);
/**
 * @brief: Parse and run the clone option at argv[*idx].
 *
 * @param idx: Index of the option, left on its last consumed argument
 * @return: CFG_CLONE_EXIT_* code or CFG_CLONE_NOT_OPT
 */
int cfg_clone_opt(USBSIDitf us, int argc, char **argv, int *idx);

#ifdef __cplusplus
  }
#endif

#endif /* _CFG_CLONE_H_ */
