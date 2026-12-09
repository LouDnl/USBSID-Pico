/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * midi.h
 * This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
 * File author: LouD
 *
 * The contents of this file are based upon and heavily inspired by the sourcecode from
 * TherapSID by Twisted Electrons: https://github.com/twistedelectrons/TherapSID
 * TeensyROM by Sensorium Embedded: https://github.com/SensoriumEmbedded/TeensyROM
 * SID Factory II by Chordian: https://github.com/Chordian/sidfactory2
 *
 * Any licensing conditions from either of the above named sources automatically
 * apply to this code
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

#ifndef _USBSID_MIDI_H_
#define _USBSID_MIDI_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Default includes */
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>

/* MIDI CC values */
#include <midi_defs.h>


/* Midi bus states */
typedef enum {
  CLAIMED,
  FREE
} bus_state;

/* Midi sysex state */
typedef enum {
  IDLE,
  RECEIVING,
  WAITING_FOR_END
} sysex_state;

/* Midi receiving type */
typedef enum {
  NONE,
  MIDI,
  SYSEX,
  ASID
} midi_type;

/* Base midi communication struct */
typedef struct {
  /* comms */
  bus_state bus;
  sysex_state state;
  midi_type type;
  int fmopl;
  int midi_bytes;
  uint8_t index;
  uint8_t streambuffer[64];     /* Normal speed max buffer size for TinyUSB */
  uint8_t last_status;          /* running status cache */
} midi_machine;

/* Global MIDI state machine (defined in midi.c) */
extern midi_machine midimachine;

/* MIDI bytes for the C64 MIDI app in the onboard emulator (Cynthcart, SID SYNTH) */
typedef struct {
  uint8_t data;
} c64midi_queue_entry_t;

#if defined(ONBOARD_EMULATOR)
/* Emulator control (SysEx SYSEX_EMULATOR), app < 0 keeps Midi.emulator_app */
enum {
  EMULATOR_STOP    = 0,
  EMULATOR_START   = 1,
  EMULATOR_RESTART = 2,
};
void emulator_command(uint8_t op, int app);
/* Hand emulator to uploaded application, call before its boot */
void emulator_upload_begin(void);
/* Tear down uploaded application, core1 only */
void emulator_upload_end(void);
#endif /* ONBOARD_EMULATOR */

/* Global MIDI CC values defaults (defined in midi.c) */
extern const midi_ccvalues midi_ccvalues_defaults;

/* Functions from midi.c */
void midi_init(void);
void process_stream(uint8_t *buffer, size_t size);
void process_usb_midi_packet(uint8_t pkt[4]);

/* MIDI clock, read-only from the engine's side (core1). Written only on
 * core0 by the realtime byte handlers in midi.c. */
uint32_t midi_clock_bpm_x100(void);     /* BPM * 100, e.g. 12000 = 120.00 BPM */
bool     midi_clock_running(void);      /* Start seen, no Stop since */
bool     midi_clock_present(void);      /* a clock pulse arrived within the last 0.5s */
uint32_t midi_clock_pulse_count(void);  /* 0..23 within the current quarter note */
uint32_t midi_clock_total_pulses(void); /* monotonic pulse count, for clock-synced division timing */


#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_MIDI_H_ */
