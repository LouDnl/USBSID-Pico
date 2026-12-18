/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * uart.h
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

#ifndef _USBSID_UART_H_
#define _USBSID_UART_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif


/* Default includes */
#include <stdint.h>
#include <stdbool.h>

/* Pico libs, board header and SDK before gpio_defs.h pin macros */
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "gpio_defs.h" /* USE_PIO_UART undefined on PCB v1.5+ */


#if PICO_RP2350

/* PIO */
#include "uart_rx.pio.h"


/* Receiver modes, exclusive at runtime: one state machine */
typedef enum {
  UART_MODE_NONE = 0,
  UART_MODE_MIDI,
  UART_MODE_SIDWRITE
} uart_mode_t;

/* Fixed state machine on pio2 */
#define UART_RX_SM          0
/* Sticky PIO flag raised by `irq 4 rel` in uart_rx.pio on SM0 */
#define UART_RX_FRAMING_IRQ 4

/* Byte queue size per mode, power of two */
#define UART_QUEUE_SIZE_MIDI     256
#define UART_QUEUE_SIZE_SIDWRITE 2048

/* Called from RX interrupt after new bytes were queued */
typedef void (*uart_rx_notify_t)(void);

/* Functions from uart.c */
bool uart_rx_start(uart_mode_t mode, uint pin, uint baud, uart_rx_notify_t notify);
void uart_rx_stop(void);
uart_mode_t uart_rx_mode(void);
bool uart_rx_peek(uint8_t *byte);
bool uart_rx_pop(uint8_t *byte);
void uart_rx_discard(void);
uint32_t uart_rx_last_us(void);
uint32_t uart_rx_dropped(void);
uint32_t uart_rx_poll_framing(void);
void uart_rx_pause(void);
void uart_rx_resume(void);

#endif /* PICO_RP2350 */


#if defined(USE_PIO_UART) && PICO_RP2350
/* Start SID write receiver, call on core 1 */
void init_uart(void);
#else
static inline void init_uart(void) { }
#endif


#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_UART_H_ */
