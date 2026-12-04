/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_skpico.h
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

#ifndef _USBSID_SID_CLONESKPICO_H_
#define _USBSID_SID_CLONESKPICO_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Default includes */
#include <stdint.h>
#include <stdbool.h>

/* Project includes required for this header */
#include <clone_chip.h>


/* Profile config size in bytes */
#define SKPICO_CFG_SIZE      64
/* First $1d value the chip treats as a command in config mode */
#define SKPICO_CFG_CMD_MIN   0xFA
/* Wait after the $1d $FF flash write, verify on board */
#define SKPICO_FLASH_WAIT_MS 100

void read_skpico_configuration(uint8_t base_address, uint8_t profile);
void auto_update_skpico_clock(uint8_t base_address, uint8_t profile);
void skpico_session_read(uint8_t base_address, uint8_t profile, uint8_t *cfg, bool *is_u64);
bool skpico_session_write(uint8_t base_address, uint8_t profile, const uint8_t *cfg, bool store);

/* Ops table from clone_skpico_ops.c */
extern const CloneOps clone_ops_skpico;


#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_SID_CLONESKPICO_H_ */
