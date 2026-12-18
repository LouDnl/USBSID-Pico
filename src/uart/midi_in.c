/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * uart/midi_in.c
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

/* Board header (via globals.h) before midi_in.h: MIDI_UART_AVAILABLE needs PICO_RP2350A */
#include <globals.h>
#include <config.h>
#include <midi.h>
#include <uart.h>
#include <uart/midi_in.h>
#include <logging.h>

#if MIDI_UART_AVAILABLE


#define MIDI_UART_BAUD             31250u
#define MIDI_UART_SYSEX_TIMEOUT_US 200000u /* No byte for 200 ms ends a SysEx */
#define MIDI_USB_SYSEX_TIMEOUT_US  500000u /* No USB packet for 500 ms ends a USB SysEx blocking serial input */
#define MIDI_UART_BUDGET           64u     /* Max loop steps per task call */

/* USB-MIDI code index numbers for packets built from serial input */
enum {
  MIDI_IN_CIN_SYSCOM2 = 0x2, /* Two byte system common */
  MIDI_IN_CIN_SYSCOM3 = 0x3, /* Three byte system common */
  MIDI_IN_CIN_SYSEX   = 0x4, /* SysEx start or continue, 3 bytes */
  MIDI_IN_CIN_SYSEND1 = 0x5, /* SysEx end with 1 byte or single byte system common */
  MIDI_IN_CIN_SYSEND2 = 0x6, /* SysEx end with 2 bytes */
  MIDI_IN_CIN_SYSEND3 = 0x7, /* SysEx end with 3 bytes */
  MIDI_IN_CIN_1BYTE   = 0xF, /* Single byte, realtime */
};

/* Packetizer result flags */
#define MIDI_IN_PACKET 0x01u /* Packet ready */
#define MIDI_IN_ABORT  0x02u /* Open SysEx cut by a status byte */

/* Serial stream packetizer state */
typedef struct {
  uint8_t status;    /* Channel status (kept for running status) or system common in progress, 0 = none */
  uint8_t expected;  /* Data bytes this status needs */
  uint8_t count;     /* Data bytes received */
  uint8_t data[2];   /* Data bytes */
  bool    in_sysex;  /* Inside F0 .. F7 */
  uint8_t sysex_n;   /* SysEx bytes held, 0-2 */
  uint8_t sysex[3];  /* SysEx bytes held */
} midi_in_parser_t;

/* Locals, core 0 only */
static midi_in_parser_t parser;
static uint8_t pending[4];         /* Packet waiting for a free parser */
static bool pending_valid = false;
static bool uart_in_active = false;
static uint32_t sysex_last_us = 0;  /* time_us_32() of last non-realtime byte popped */

/* Set by pause and resume on any core, consumed by midi_uart_task() */
static volatile bool uart_resync = false;


/**
 * @brief Fill a USB-MIDI event packet, cable 0
 *
 * @param uint8_t pkt[4], destination
 * @param uint8_t cin, code index number
 * @param uint8_t b1, first MIDI byte
 * @param uint8_t b2, second MIDI byte or 0
 * @param uint8_t b3, third MIDI byte or 0
 */
static inline void midi_uart_set_packet(uint8_t pkt[4], uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
  pkt[0] = (uint8_t)(cin & 0x0F);
  pkt[1] = b1;
  pkt[2] = b2;
  pkt[3] = b3;
  return;
}

/**
 * @brief Reset packetizer state
 */
static inline void midi_uart_parser_reset(void)
{
  memset(&parser, 0, sizeof parser);
  return;
}

/**
 * @brief Turn one serial MIDI byte into at most one USB-MIDI event packet
 *
 * Tracks running status, builds channel voice packets (CIN 0x8-0xE),
 * system common packets (CIN 0x2, 0x3, 0x5), SysEx packets per 3 bytes
 * (CIN 0x4) and on 0xF7 (CIN 0x5-0x7). Realtime bytes become CIN 0xF
 * packets anywhere, inside a SysEx too, without touching state.
 *
 * @param uint8_t byte, received byte
 * @param uint8_t pkt[4], packet output, valid when MIDI_IN_PACKET is set
 * @return uint8_t MIDI_IN_PACKET and or MIDI_IN_ABORT flags
 */
static uint8_t midi_uart_packetize(uint8_t byte, uint8_t pkt[4])
{
  uint8_t ret = 0;

  /* Realtime: single byte, allowed anywhere */
  if (byte >= 0xF8) {
    midi_uart_set_packet(pkt, MIDI_IN_CIN_1BYTE, byte, 0, 0);
    return MIDI_IN_PACKET;
  }

  /* Status bytes */
  if (byte & 0x80) {
    parser.count = 0;
    if (byte == 0xF7) { /* End of SysEx */
      parser.status = 0;
      if (!parser.in_sysex) return 0; /* Stray end, ignore */
      parser.sysex[parser.sysex_n++] = byte;
      midi_uart_set_packet(pkt, (uint8_t)(MIDI_IN_CIN_SYSEND1 + (parser.sysex_n - 1)),
        parser.sysex[0],
        (parser.sysex_n > 1 ? parser.sysex[1] : 0),
        (parser.sysex_n > 2 ? parser.sysex[2] : 0));
      parser.in_sysex = false;
      parser.sysex_n = 0;
      return MIDI_IN_PACKET;
    }
    if (parser.in_sysex) { /* Any other status cuts an open SysEx */
      parser.in_sysex = false;
      parser.sysex_n = 0;
      ret |= MIDI_IN_ABORT;
    }
    if (byte == 0xF0) { /* Start of SysEx, cancels running status */
      parser.status = 0;
      parser.in_sysex = true;
      parser.sysex[0] = byte;
      parser.sysex_n = 1;
      return ret;
    }
    if (byte < 0xF0) { /* Channel voice, 0xC0-0xDF carry one data byte */
      parser.status = byte;
      parser.expected = (((byte & 0xE0) == 0xC0) ? 1 : 2);
      return ret;
    }
    /* System common, cancels running status */
    parser.status = 0;
    switch (byte) {
      case 0xF1:  /* MIDI Time Code Qtr. Frame */
      case 0xF3:  /* Song Select */
        parser.status = byte;
        parser.expected = 1;
        break;
      case 0xF2:  /* Song Position Pointer */
        parser.status = byte;
        parser.expected = 2;
        break;
      case 0xF6:  /* Tune request */
        midi_uart_set_packet(pkt, MIDI_IN_CIN_SYSEND1, byte, 0, 0);
        ret |= MIDI_IN_PACKET;
        break;
      default:    /* 0xF4, 0xF5 undefined, ignore */
        break;
    }
    return ret;
  }

  /* Data bytes */
  if (parser.in_sysex) {
    parser.sysex[parser.sysex_n++] = byte;
    if (parser.sysex_n == 3) {
      midi_uart_set_packet(pkt, MIDI_IN_CIN_SYSEX, parser.sysex[0], parser.sysex[1], parser.sysex[2]);
      parser.sysex_n = 0;
      return MIDI_IN_PACKET;
    }
    return 0;
  }
  if (parser.status == 0) return 0; /* No status to attach to, drop */
  parser.data[parser.count++] = byte;
  if (parser.count < parser.expected) return 0;
  parser.count = 0;

  uint8_t cin;
  if (parser.status < 0xF0) {
    cin = (uint8_t)(parser.status >> 4);
  } else {
    cin = ((parser.expected == 1) ? MIDI_IN_CIN_SYSCOM2 : MIDI_IN_CIN_SYSCOM3);
  }
  midi_uart_set_packet(pkt, cin, parser.status, parser.data[0], ((parser.expected == 2) ? parser.data[1] : 0));
  if (parser.status >= 0xF0) parser.status = 0; /* No running status for system common */
  return MIDI_IN_PACKET;
}

/**
 * @brief True when a packet may enter shared MIDI parser
 *
 * Realtime packets always pass, they never touch streambuffer.
 * Others pass while parser is free or UART owns an open SysEx.
 *
 * @param const uint8_t pkt[4], packet to check
 * @return bool true when packet may be fed
 */
static inline bool midi_uart_may_feed(const uint8_t pkt[4])
{
  if (((pkt[0] & 0x0F) == MIDI_IN_CIN_1BYTE) && (pkt[1] >= 0xF8)) return true;
  return ((midimachine.bus != CLAIMED) || (midi_sysex_owner == MIDI_OWNER_UART));
}

/**
 * @brief Feed one packet to shared MIDI parser as UART input
 *
 * Releases held USB MIDI packets when this packet ended a UART owned SysEx.
 *
 * @param uint8_t pkt[4], packet to feed
 */
static void midi_uart_feed(uint8_t pkt[4])
{
  midi_owner_t owner_before = midi_sysex_owner;
  midi_input_src = MIDI_OWNER_UART;
  process_usb_midi_packet(pkt);
  midi_input_src = MIDI_OWNER_USB;
  if ((owner_before == MIDI_OWNER_UART) && (midi_sysex_owner != MIDI_OWNER_UART)) {
    usb_midi_flush_pending();
  }
  return;
}

/**
 * @brief Free shared MIDI parser and clear SysEx owner
 */
static void midi_uart_parser_free(void)
{
  midimachine.index = 0;
  midimachine.state = IDLE;
  midimachine.bus = FREE;
  midimachine.type = NONE;
  midimachine.last_status = 0;
  midi_sysex_owner = MIDI_OWNER_NONE;
  return;
}

/**
 * @brief End a UART owned SysEx: reset parser, clear owner, release USB MIDI
 *
 * @param const char *reason, log text
 */
static void midi_uart_sysex_release(const char *reason)
{
  if (midi_sysex_owner != MIDI_OWNER_UART) return;
  midi_uart_parser_free();
  usWRN("[MIDI] UART SysEx %s, parser reset\n", reason);
  usb_midi_flush_pending();
  return;
}

/**
 * @brief End a USB owned SysEx that blocks serial input without a USB packet for 500 ms
 *
 * Runs only while serial input waits, a USB SysEx alone is never touched.
 */
static void midi_uart_usb_sysex_check(void)
{
  if ((midi_sysex_owner != MIDI_OWNER_USB) || (midimachine.bus != CLAIMED)) return;
  if (!pending_valid || midi_uart_may_feed(pending)) return;  /* Run only while a serial packet is held */
  if ((uint32_t)(time_us_32() - usb_midi_last_us) <= MIDI_USB_SYSEX_TIMEOUT_US) return;
  midi_uart_parser_free();
  usWRN("[MIDI] USB SysEx timed out, serial input waiting, parser reset\n");
  usb_midi_flush_pending();
  return;
}

/**
 * @brief Drop input cut by a flash save and restart packetizer
 *
 * Discards queued bytes and held packet, resets running status and partial
 * packets, ends a UART owned SysEx and releases held USB MIDI.
 */
static void midi_uart_resync_consume(void)
{
  if (!uart_resync) return;
  uart_resync = false;  /* Clear first, a later pause or resume sets it again */
  uart_rx_discard();
  pending_valid = false;
  midi_uart_parser_reset();
  sysex_last_us = time_us_32();
  midi_uart_sysex_release("dropped, flash save");
  return;
}

/**
 * @brief Start serial MIDI in on a GPIO: claim pio2 SM0, load uart_rx, 31250 baud 8N1
 *
 * @note call on core 0 (RX IRQ is bound to the calling core) and before cyw43_arch_init
 * @param uint8_t pin GPIO
 */
void midi_uart_init(uint8_t pin)
{
  if (uart_in_active) return;
  if (!uart_rx_start(UART_MODE_MIDI, (uint)pin, MIDI_UART_BAUD, NULL)) {
    usERR("[MIDI] UART in on GPIO %u not started\n", pin);
    return;
  }
  midi_uart_parser_reset();
  pending_valid = false;
  sysex_last_us = time_us_32();
  uart_in_active = true;
  usNFO("[MIDI] UART in on GPIO %u, %u baud\n", pin, MIDI_UART_BAUD);
  return;
}

/**
 * @brief Drain received bytes into MIDI parser, call every core 0 loop pass
 *
 * Bytes stay queued while USB owns an open SysEx, realtime bytes excepted.
 * A UART SysEx without a non-realtime byte for 200 ms is dropped and parser reset.
 * A USB SysEx blocking serial input without a USB packet for 500 ms is dropped too.
 * All input is discarded while MIDI is disabled in config.
 */
void midi_uart_task(void)
{
  if (!uart_in_active) return;
  (void)uart_rx_poll_framing();
  midi_uart_resync_consume();  /* Flash save cut input: start clean */

  uint8_t byte;

  /* Follow global MIDI enable: drop all input */
  if (!usbsid_config.Midi.enabled) {
    uart_rx_discard();
    pending_valid = false;
    if (parser.in_sysex || parser.status) midi_uart_parser_reset();
    midi_uart_sysex_release("dropped, MIDI disabled");
    return;
  }

  midi_uart_usb_sysex_check();

  for (uint32_t n = 0; n < MIDI_UART_BUDGET; n++) {
    if (uart_resync) break;  /* Save ran from a fed packet, resync on next call */
    if (pending_valid) {
      if (!midi_uart_may_feed(pending)) {
        /* Realtime bytes pass a held packet */
        if (uart_rx_peek(&byte) && (byte >= 0xF8)) {
          (void)uart_rx_pop(&byte);
          uint8_t rt[4];
          midi_uart_set_packet(rt, MIDI_IN_CIN_1BYTE, byte, 0, 0);
          midi_uart_feed(rt);
          continue;
        }
        break;
      }
      pending_valid = false;
      midi_uart_feed(pending);
      if (uart_resync) break;  /* Fed packet ran a save, pop nothing more */
    }
    if (!uart_rx_pop(&byte)) break;
    if (byte < 0xF8) sysex_last_us = time_us_32();  /* Stamp non-realtime bytes only, realtime never holds a SysEx open */
    uint8_t flags = midi_uart_packetize(byte, pending);
    if (flags & MIDI_IN_ABORT) midi_uart_sysex_release("cut by status byte");
    if (flags & MIDI_IN_PACKET) pending_valid = true;
  }

  /* No non-realtime byte for 200 ms while a SysEx is open: drop it */
  if (parser.in_sysex || (midi_sysex_owner == MIDI_OWNER_UART)) {
    uint32_t last = sysex_last_us;
    uint32_t current = time_us_32();
    if (!pending_valid && !uart_rx_peek(&byte)
        && ((uint32_t)(current - last) > MIDI_UART_SYSEX_TIMEOUT_US)) {
      if (parser.in_sysex) {
        parser.in_sysex = false;
        parser.sysex_n = 0;
        if (midi_sysex_owner != MIDI_OWNER_UART) usWRN("[MIDI] UART SysEx timed out before first packet\n");
      }
      midi_uart_sysex_release("timed out");
    }
  }
  return;
}

/**
 * @brief True when midi_uart_init() ran
 */
bool midi_uart_active(void)
{
  return uart_in_active;
}

/**
 * @brief Bytes dropped because receive queue was full, framing errors in `*framing`
 *
 * @param uint32_t *framing, receives framing error count, may be NULL
 * @return uint32_t dropped byte count
 */
uint32_t midi_uart_dropped(uint32_t *framing)
{
  if (!uart_in_active) {
    if (framing) *framing = 0;
    return 0;
  }
  if (framing) *framing = uart_rx_poll_framing();
  return uart_rx_dropped();
}

/**
 * @brief Stop serial MIDI in before a flash erase or program, nesting safe
 *
 * Halts receiver SM and masks its interrupt: flash access blocks interrupts
 * long enough to overflow RX FIFO. Flags a resync for midi_uart_task().
 *
 * @note safe from either core, no logging
 */
void midi_uart_pause(void)
{
  if (!uart_in_active) return;
  uart_rx_pause();
  uart_resync = true;
  return;
}

/**
 * @brief Restart serial MIDI in after a flash erase or program, nesting safe
 *
 * Restarts receiver SM on a fresh start bit and flags a resync:
 * midi_uart_task() drops input cut by a pause.
 *
 * @note safe from either core, no logging
 */
void midi_uart_resume(void)
{
  if (!uart_in_active) return;
  uart_rx_resume();
  uart_resync = true;
  return;
}


#endif /* MIDI_UART_AVAILABLE */
