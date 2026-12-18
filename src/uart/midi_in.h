/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * uart/midi_in.h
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

#ifndef _USBSID_UART_MIDI_IN_H_
#define _USBSID_UART_MIDI_IN_H_
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "gpio_defs.h"  /* MIDI_UART_AVAILABLE */

#ifdef __cplusplus
extern "C" {
#endif

#if MIDI_UART_AVAILABLE
/**
 * @brief Start serial MIDI in on a GPIO: claim pio2 SM0, load uart_rx, 31250 baud 8N1
 * @note call on core 0 (RX IRQ is bound to the calling core) and before cyw43_arch_init
 * @param uint8_t pin GPIO
 */
void midi_uart_init(uint8_t pin);

/**
 * @brief Drain received bytes into the MIDI parser, call every core 0 loop pass
 */
void midi_uart_task(void);

/**
 * @brief True when midi_uart_init() ran
 */
bool midi_uart_active(void);

/**
 * @brief Bytes dropped because the receive queue was full, framing errors in `*framing`
 */
uint32_t midi_uart_dropped(uint32_t *framing);

/**
 * @brief Stop serial MIDI in before a flash erase or program, nesting safe
 * @note safe from either core, no logging
 */
void midi_uart_pause(void);

/**
 * @brief Restart serial MIDI in after a flash erase or program, nesting safe
 * @note safe from either core, no logging; midi_uart_task() resyncs input
 */
void midi_uart_resume(void);
#else
static inline void midi_uart_init(uint8_t pin) { (void)pin; }
static inline void midi_uart_task(void) { }
static inline bool midi_uart_active(void) { return false; }
static inline uint32_t midi_uart_dropped(uint32_t *framing) { if (framing) *framing = 0; return 0; }
static inline void midi_uart_pause(void) { }
static inline void midi_uart_resume(void) { }
#endif

#ifdef __cplusplus
}
#endif

#endif /* _USBSID_UART_MIDI_IN_H_ */
