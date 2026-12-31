/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_fmopl.h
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
 * Arguments of SET_CONFIG BOARD_FMOPL: buffer[2] enabled, buffer[3] SID number
 * 1-4. Firmware assigns FMOpl by SID number, enabled with SID number 0
 * clears the assignment. Slots are socket 1 SID 1, socket 1 SID 2, socket 2
 * SID 1 and socket 2 SID 2.
 */

#ifndef _CFG_CLONE_FMOPL_H_
#define _CFG_CLONE_FMOPL_H_
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "usbsid_protocol.h"

enum {
  CFG_FMOPL_SLOTS = 4,
  CFG_FMOPL_TYPE  = 4,     /* SID type FMOpl */
  CFG_FMOPL_NO_ID = 0xFF,  /* Slot without address */
};

typedef struct CfgFmoplSlots {
  uint8_t id[CFG_FMOPL_SLOTS];    /* SID id 0-3, CFG_FMOPL_NO_ID without address */
  uint8_t type[CFG_FMOPL_SLOTS];  /* SID type */
  uint8_t chiptype[2];            /* Chip type of socket 1 and 2 */
} CfgFmoplSlots;

/* Masks hold one bit per slot */
typedef struct CfgFmoplPick {
  uint8_t sidno;        /* SID number 1-4 to assign, 0 for none */
  uint8_t unaddressed;  /* Typed FMOpl without address */
  uint8_t refused;      /* Typed FMOpl on SID 1 of a SIDKick-pico */
  uint8_t cleared;      /* Typed FMOpl and cleared by assigning sidno */
} CfgFmoplPick;

/**
 * @brief: SID ids of all four slots for a socket setup, as the firmware numbers them.
 *
 * @param en1: socket 1 enabled
 * @param ds1: socket 1 dual SID
 * @param en2: socket 2 enabled
 * @param ds2: socket 2 dual SID
 * @param flipped: flipped addresses
 * @param mixed: mixed addresses, quad SID only
 * @param id: receives id of each slot
 */
static inline void cfg_fmopl_ids(bool en1, bool ds1, bool en2, bool ds2, bool flipped, bool mixed,
                                 uint8_t id[CFG_FMOPL_SLOTS])
{
  enum { X = CFG_FMOPL_NO_ID };
  /* Matches the firmware address_table, address / 0x20 */
  static const uint8_t table[22][CFG_FMOPL_SLOTS] = {
    { X, X, X, X }, { X, X, X, X }, { X, X, 0, X }, { X, X, 0, 1 },  /*  0 ~  3 */
    { X, X, X, X }, { X, X, X, X }, { X, X, 0, X }, { X, X, 0, 1 },  /*  4 ~  7 */
    { 0, X, X, X }, { 0, X, X, X }, { 0, X, 1, X }, { 0, X, 1, 2 },  /*  8 ~ 11 */
    { 0, 1, X, X }, { 0, 1, X, X }, { 0, 1, 2, X }, { 0, 1, 2, 3 },  /* 12 ~ 15 */
    { 1, X, 0, X }, { 2, 3, 0, 1 }, { 0, 3, 1, 2 }, { 1, 3, 0, 2 },  /* 16 ~ 19 */
    { 2, X, 0, 1 }, { 1, 2, 0, X },                                  /* 20 ~ 21 */
  };
  int idx = (en1 ? 8 : 0) | (ds1 ? 4 : 0) | (en2 ? 2 : 0) | (ds2 ? 1 : 0);
  if (idx == 10 && flipped) {
    idx = 16;
  } else if (idx == 11 && flipped) {
    idx = 20;
  } else if (idx == 14 && flipped) {
    idx = 21;
  } else if (idx == 15 && (flipped || mixed)) {
    idx = 16 | (flipped ? 1 : 0) | (mixed ? 2 : 0);
  }
  memcpy(id, table[idx], CFG_FMOPL_SLOTS);
}

/**
 * @brief: Pick SID number of the first usable slot typed FMOpl.
 *
 * @param s: ids, SID types and chip types
 * @return: SID number and the slots that cannot hold or lose FMOpl
 */
static inline CfgFmoplPick cfg_fmopl_pick(const CfgFmoplSlots *s)
{
  CfgFmoplPick p = { 0, 0, 0, 0 };
  for (int i = 0; i < CFG_FMOPL_SLOTS; i++) {
    if (s->type[i] != CFG_FMOPL_TYPE) continue;
    if (s->id[i] >= CFG_FMOPL_SLOTS) {
      p.unaddressed |= (uint8_t)(1 << i);
    } else if ((i % 2) == 0 && s->chiptype[i / 2] == CHIP_SKPICO) {
      p.refused |= (uint8_t)(1 << i);
    } else if (p.sidno == 0) {
      p.sidno = (uint8_t)(s->id[i] + 1);
    } else {
      p.cleared |= (uint8_t)(1 << i);
    }
  }
  if (p.sidno != 0) p.cleared |= (uint8_t)(p.unaddressed | p.refused);
  return p;
}

/**
 * @brief: Arguments of the FMOpl command.
 *
 * @param enable: requested FMOpl state
 * @param p: result of cfg_fmopl_pick(), used to enable only
 * @param en: receives buffer[2]
 * @param sidno: receives buffer[3]
 * @return: false when nothing may be sent, no SID can hold FMOpl
 */
static inline bool cfg_fmopl_command(bool enable, const CfgFmoplPick *p, uint8_t *en, uint8_t *sidno)
{
  if (enable && p->sidno == 0) return false;
  *en = enable ? 1 : 0;
  *sidno = enable ? p->sidno : 0;
  return true;
}

#endif /* _CFG_CLONE_FMOPL_H_ */
