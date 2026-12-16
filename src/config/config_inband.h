/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * config_inband.h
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

#ifndef _USBSID_INBAND_H_
#define _USBSID_INBAND_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Default includes */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* Pico SDK */
#include "pico.h"


/* In-band config mode over plain SID register writes and reads
 *
 * Off by default: key is ignored until config enables it (SET_INBAND).
 *
 * Key: four consecutive writes to one SID slot, $1F=$55, $1E=$53, $1D=$42,
 * $1F=$43. Steps 1-3 reach the bus, step 4 is consumed and turns config
 * mode on for that slot. Any other write to that slot resets its key.
 *
 * Config mode: writes to keyed slot go to mailbox, writes to other slots
 * are dropped, all SIDs muted. Reads of keyed slot return mailbox
 * registers, reads of other slots return sid_memory.
 *
 * Mailbox, register offsets of keyed slot:
 *   $00-$0F  W/R packet bytes, a USBSID-Pico packet ($D2 <cmd> <args>)
 *   $10      W execute, value = packet length 1-16; R state
 *   $11      R reply length
 *   $12      W reply read index 0-63; R reply byte at index, index + 1
 *   $13/$14  R $55/$43 config mode marker
 *   $1F      W $58 leaves config mode
 *
 * Config mode ends on $1F=$58, 5 s without keyed slot access, RESET_SID
 * command, USB mount, unmount or suspend, reboot.
 */

/* rtype routing config replies into mailbox, see write_back_data() */
#define INBAND_RTYPE 'M'

/* Mailbox states, register $10 */
enum InbandState
{
  INBAND_IDLE     = 0x00,
  INBAND_BUSY     = 0x01,
  INBAND_REPLY    = 0x02,  /* Reply ready */
  INBAND_DONE     = 0x03,  /* Done without reply */
  INBAND_BAD_LEN  = 0x81,
  INBAND_REFUSED  = 0x82,  /* Config awaits acknowledge, only CONFIG passes */
  INBAND_UNKNOWN  = 0x83,  /* Unknown command type */
};

/* Core 0 only: config mode on */
extern bool inband_active;
/* Core 0 only: config mode on or a key in progress */
extern bool inband_watch;

/**
 * @brief Check whether a SID write needs inband_write()
 *
 * @param uint8_t address SID register address
 * @return bool true while config mode or a key runs, or for registers $1D-$1F
 */
static __force_inline bool inband_wants(uint8_t address)
{
  return (__builtin_expect(inband_watch, 0)
    || __builtin_expect(((address & 0x1F) >= 0x1D), 0));
}

/**
 * @brief Track key, feed mailbox while config mode is on
 *
 * @param uint8_t address SID register address
 * @param uint8_t data value written
 * @return bool true if write is consumed and must not reach the bus
 */
bool inband_write(uint8_t address, uint8_t data);

/**
 * @brief Read a register while config mode is on
 *
 * @param uint8_t address SID register address
 * @return uint8_t mailbox register for keyed slot, sid_memory otherwise
 */
uint8_t inband_read(uint8_t address);

/**
 * @brief Append config reply bytes to mailbox reply, max 64 bytes
 *
 * @param const uint8_t * data reply bytes
 * @param size_t n number of bytes
 */
void inband_reply(const uint8_t *data, size_t n);

/**
 * @brief Leave config mode and unmute, no-op while config mode is off
 */
void inband_exit(void);

/**
 * @brief Request config mode exit from USB callbacks, inband_task() runs it
 */
void inband_request_exit(void);

/**
 * @brief Run pending packet, handle exit requests and timeouts
 * @note Core 0 loop, call while inband_watch is set
 */
void inband_task(void);

#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_INBAND_H_ */
