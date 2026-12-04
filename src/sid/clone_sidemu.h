/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_sidemu.h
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

#ifndef _USBSID_SID_SIDEMU_H_
#define _USBSID_SID_SIDEMU_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Project includes required for this header */
#include <clone_chip.h>


#define SIDEMU_WAIT_CYCLES       38  /* 16 nops * 2 cycles + 1x rts 6 cycles == 38 cycles */

#define SIDEMU_CFG_OFFSET        0x1e
#define SIDEMU_CFG_DATA          0x1f

#define SIDEMU_OFFS_ID           0xfe
#define SIDEMU_OFFS_CMD          0xff

#define SIDEMU_CMD_1             0x42 /* #66 */
#define SIDEMU_CMD_2             0x45 /* #69 */
#define SIDEMU_CMD_3             0x60 /* #96 */

#define SIDEMU_CMD_RELOAD_CONFIG 0xfe
#define SIDEMU_CMD_SAVE_CONFIG   0xff

#define SIDEMU_BUILD_YEAR_HI     0x01
#define SIDEMU_BUILD_YEAR_LO     0x02
#define SIDEMU_BUILD_YEAR_MONTH  0x03
#define SIDEMU_BUILD_YEAR_DAY    0x04
#define SIDEMU_BUILD_YEAR_HOUR   0x05
#define SIDEMU_BUILD_YEAR_MINUTE 0x06
#define SIDEMU_BUILD_YEAR_SECOND 0x07

#define SIDEMU_BOARD_HW_ID       0x08
#define SIDEMU_BOARD_MAJOR_V     0x09
#define SIDEMU_BOARD_MINOR_V     0x0a

#define SIDEMU_MODEL_R2          0x00
#define SIDEMU_MODEL_R3          0x01
#define SIDEMU_MODEL_R4          0x02
#define SIDEMU_MODEL_R4AR        0x03
#define SIDEMU_MODEL_R5          0x04
#define SIDEMU_MODEL_CUSTOM1     0x05
#define SIDEMU_MODEL_CUSTOM2     0x06
#define SIDEMU_MODEL_CUSTOM3     0x07
#define SIDEMU_MODEL_MASK        0x07 /* Model bits in the mixer flags */

#define SIDEMU_OFFS_MIXER_FLAGS  0x00 /* Mixer flags, model in bits 0..2 */
#define SIDEMU_OFFS_CUSTOM1_FLAG 0x10 /* Custom model 1 flags */
#define SIDEMU_OFFS_CUSTOM2_FLAG 0x20 /* Custom model 2 flags */
#define SIDEMU_OFFS_CUSTOM3_FLAG 0x30 /* Custom model 3 flags */
#define SIDEMU_CUSTOM_8580_CORE  0x02 /* Custom model uses the 8580 core */
#define SIDEMU_CUSTOM_ENABLED    0x01 /* Custom model enabled */
#define SIDEMU_CUSTOM_STRIDE     0x10 /* Offset step between custom models */

#define SIDEMU_ID_FIRST          0x53 /* 'S', first ID char at offset $fe */
#define SIDEMU_SAVE_WAIT_MS      100  /* Wait after the save command, verify on board */


/* Ops table from clone_sidemu.c */
extern const CloneOps clone_ops_sidemu;


#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_SID_SIDEMU_H_ */
