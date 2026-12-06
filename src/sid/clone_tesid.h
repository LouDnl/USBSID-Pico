/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_tesid.h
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

#ifndef _USBSID_SID_TESID_H_
#define _USBSID_SID_TESID_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Project includes required for this header */
#include <clone_chip.h>

/* TESID R2 has no R/W line and never drives the bus: it cannot be
 * detected and its config cannot be read back. Its ops are blind,
 * the gate skips probe and readback and the SID type is sent from
 * board config at boot and on config apply.
 * TESID R3 adds readback, which allows detection and read_type.
 */

/* Registers */
#define TESID_REG1  0x1f
#define TESID_REG2  0x1e
#define TESID_REG3  0x1d
/* Config mode values */
#define TESID_D     0x44 /* 'D' */
#define TESID_I     0x49 /* 'I' */
#define TESID_S     0x53 /* 'S' */
#define TESID_E     0x45 /* 'E' */
#define TESID_6581  0x36 /* '6' */
#define TESID_8580  0x38 /* '8' */


/* Ops table from clone_tesid.c */
extern const CloneOps clone_ops_tesid;


#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_SID_TESID_H_ */
