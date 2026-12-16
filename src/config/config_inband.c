/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * config_inband.c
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

#include <string.h>

#include "pico/stdlib.h"

#include <globals.h> /* Includes macros, sid_defs & usbsid_defs */
#include <usbsid.h>
#include <config.h>
#include <bus.h>
#include <sid.h>
#include <logging.h>
#include <config_inband.h>


#define INBAND_TIMEOUT_US  5000000u  /* Idle and partial key timeout */
#define INBAND_PACKET_MAX  16
#define INBAND_REPLY_MAX   64
#define INBAND_KEY_STEPS   4
#define INBAND_SLOTS       4

/* Mailbox registers */
#define INBAND_REG_EXEC    0x10
#define INBAND_REG_RLEN    0x11
#define INBAND_REG_RDATA   0x12
#define INBAND_REG_MARK1   0x13
#define INBAND_REG_MARK2   0x14
#define INBAND_REG_EXIT    0x1F
#define INBAND_EXIT_VALUE  0x58

/* Key, register and value per step */
static const uint8_t inband_key[INBAND_KEY_STEPS][2] = {
  { 0x1F, 0x55 }, { 0x1E, 0x53 }, { 0x1D, 0x42 }, { 0x1F, 0x43 },
};

/* Core 0 only, written from process_buffer(), inband_task() and USB callbacks */
bool inband_active = false;
bool inband_watch = false;

static uint8_t  key_step[INBAND_SLOTS] = {0};
static uint32_t key_us[INBAND_SLOTS] = {0};

static uint8_t  inband_slot = 0;
static uint8_t  inband_state = INBAND_IDLE;
static uint8_t  packet[INBAND_PACKET_MAX] = {0};
static uint8_t  packet_len = 0;
static uint8_t  reply[INBAND_REPLY_MAX] = {0};
static uint8_t  reply_len = 0;
static uint8_t  reply_idx = 0;
static uint32_t touch_us = 0;
static bool     was_muted = false;
static bool     exit_req = false;

/* Zero padded copy for handle_config_request(), handlers read fixed offsets */
static uint8_t  cfg_buffer[MAX_BUFFER_SIZE] = {0};


/**
 * @brief Recalculate inband_watch from mode and key trackers
 */
static inline void inband_update_watch(void)
{
  inband_watch = (inband_active
    || (key_step[0] | key_step[1] | key_step[2] | key_step[3]));
}

/**
 * @brief Enter config mode on a slot and mute all SIDs
 *
 * @param uint8_t slot SID slot 0-3
 */
static void inband_enter(uint8_t slot)
{
  memset(key_step, 0, sizeof(key_step));
  memset(packet, 0, sizeof(packet));
  inband_slot = slot;
  inband_state = INBAND_IDLE;
  packet_len = reply_len = reply_idx = 0;
  exit_req = false;
  touch_us = time_us_32();
  inband_active = inband_watch = true;
  was_muted = get_muted_state();
  if (!was_muted) mute_sid();
  usDBG("[INBAND] Config mode on, slot %u\n", slot);
}

/**
 * @brief Leave config mode and unmute, no-op while config mode is off
 */
void inband_exit(void)
{
  if (!inband_active) return;
  inband_active = false;
  exit_req = false;
  inband_state = INBAND_IDLE;
  packet_len = reply_len = reply_idx = 0;
  memset(key_step, 0, sizeof(key_step));
  inband_update_watch();
  if (!was_muted) unmute_sid();
  usDBG("[INBAND] Config mode off\n");
}

/**
 * @brief Request config mode exit, inband_task() runs it
 */
void inband_request_exit(void)
{
  if (inband_active) exit_req = true;
}

/**
 * @brief Track key, feed mailbox while config mode is on
 *
 * @param uint8_t address SID register address
 * @param uint8_t data value written
 * @return bool true if write is consumed
 */
bool __no_inline_not_in_flash_func(inband_write)(uint8_t address, uint8_t data)
{
  uint8_t slot = ((address >> 5) & 0x3);
  uint8_t reg = (address & 0x1F);

  if (inband_active) {
    if (slot != inband_slot) return true;  /* Drop writes to other slots */
    touch_us = time_us_32();
    if (inband_state == INBAND_BUSY) {
      /* Keep packet and reply intact until execution */
      if ((reg == INBAND_REG_EXIT) && (data == INBAND_EXIT_VALUE)) exit_req = true;
      return true;
    }
    if (reg < INBAND_PACKET_MAX) {
      packet[reg] = data;
    } else if (reg == INBAND_REG_EXEC) {
      reply_len = reply_idx = 0;
      if ((data == 0) || (data > INBAND_PACKET_MAX)) {
        inband_state = INBAND_BAD_LEN;
      } else {
        packet_len = data;
        inband_state = INBAND_BUSY;  /* inband_task() executes */
      }
    } else if (reg == INBAND_REG_RDATA) {
      reply_idx = (data & (INBAND_REPLY_MAX - 1));
    } else if ((reg == INBAND_REG_EXIT) && (data == INBAND_EXIT_VALUE)) {
      inband_exit();
    }
    return true;
  }

  /* Disabled: no key tracking, write goes to bus. An open session runs on */
  if (!usbsid_config.inband_config) return false;

  /* Key tracker, any other write to this slot restarts it */
  uint8_t step = key_step[slot];
  if ((reg == inband_key[step][0]) && (data == inband_key[step][1])) {
    if (++step == INBAND_KEY_STEPS) {
      inband_enter(slot);
      return true;  /* Consume key step 4 */
    }
  } else {
    step = ((reg == inband_key[0][0]) && (data == inband_key[0][1])) ? 1 : 0;
  }
  key_step[slot] = step;
  if (step) key_us[slot] = time_us_32();
  inband_update_watch();
  return false;
}

/**
 * @brief Read mailbox register of keyed slot, sid_memory of other slots
 *
 * @param uint8_t address SID register address
 * @return uint8_t register value
 */
uint8_t __no_inline_not_in_flash_func(inband_read)(uint8_t address)
{
  uint8_t slot = ((address >> 5) & 0x3);
  uint8_t reg = (address & 0x1F);

  if (slot != inband_slot) return sid_memory[(address & 0x7F)];
  touch_us = time_us_32();
  if (reg < INBAND_PACKET_MAX) return packet[reg];
  switch (reg) {
    case INBAND_REG_EXEC:
      return inband_state;
    case INBAND_REG_RLEN:
      return reply_len;
    case INBAND_REG_RDATA: {
      uint8_t v = ((reply_idx < reply_len) ? reply[reply_idx] : 0x00);
      if (reply_idx < INBAND_REPLY_MAX) reply_idx++;
      return v;
    }
    case INBAND_REG_MARK1:
      return 0x55;
    case INBAND_REG_MARK2:
      return 0x43;
    default:
      return 0x00;
  }
}

/**
 * @brief Append config reply bytes to mailbox reply, max 64 bytes
 *
 * @param const uint8_t * data reply bytes
 * @param size_t n number of bytes
 */
void inband_reply(const uint8_t *data, size_t n)
{
  size_t room = (size_t)(INBAND_REPLY_MAX - reply_len);
  if (n > room) n = room;
  memcpy(&reply[reply_len], data, n);
  reply_len = (uint8_t)(reply_len + n);
}

/**
 * @brief Execute mailbox packet the way process_buffer() runs a COMMAND
 *
 * Runs CONFIG packets through handle_config_request() with replies routed
 * into mailbox. Other packet types are refused.
 */
static void inband_execute(void)
{
  uint8_t command = ((packet[0] & PACKET_TYPE) >> 6);
  uint8_t subcommand = (packet[0] & COMMAND_MASK);
  uint8_t len = packet_len;

  reply_len = reply_idx = 0;
  if ((command != COMMAND) || (subcommand != CONFIG)) {
    inband_state = (config_unacknowledged() ? INBAND_REFUSED : INBAND_UNKNOWN);
    return;
  }
  if (len < 2) {
    inband_state = INBAND_BAD_LEN;
    return;
  }
  memset(cfg_buffer, 0, sizeof(cfg_buffer));
  memcpy(cfg_buffer, &packet[1], (len - 1));
  /* Same bus claim rule as process_buffer() */
  if (!config_is_query(cfg_buffer[0])) bus_try_claim(BUS_OWNER_USB);
  char saved_rtype = rtype;
  rtype = INBAND_RTYPE;
  handle_config_request(cfg_buffer, (uint32_t)(len - 1));
  rtype = saved_rtype;
  memset(cfg_buffer, 0, sizeof(cfg_buffer));
  inband_state = ((reply_len > 0) ? INBAND_REPLY : INBAND_DONE);
  touch_us = time_us_32();
}

/**
 * @brief Run pending packet, handle exit requests and timeouts
 */
void inband_task(void)
{
  uint32_t now = time_us_32();

  if (inband_active) {
    if (inband_state == INBAND_BUSY) {
      inband_execute();
      return;
    }
    if (exit_req || ((now - touch_us) > INBAND_TIMEOUT_US)) {
      bus_try_claim(BUS_OWNER_USB);  /* Unmute writes to bus */
      inband_exit();
    }
    return;
  }

  /* Drop stale partial keys */
  for (uint8_t s = 0; s < INBAND_SLOTS; s++) {
    if (key_step[s] && ((now - key_us[s]) > INBAND_TIMEOUT_US)) key_step[s] = 0;
  }
  inband_update_watch();
}
