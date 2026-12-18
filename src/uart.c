/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * uart.c
 * This file is part of USBSID-Pico (https://github.com/LouDnl/USBSID-Pico)
 * File author: LouD
 *
 * The contents of this file are based upon and heavily inspired by the sourcecode
 * from the original file: pico-examples/pio/uart_rx/uart_rx.c
 * Licensing conditions from the above named source automatically apply to this
 * Copyright (c) 2021 Raspberry Pi (Trading) Ltd.
 * SPDX-License-Identifier: BSD-3-Clause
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

#include <globals.h>
#include <uart.h>
#include <logging.h>

#if PICO_RP2350

#ifdef USE_PIO_UART
#include <uart/sidwrites.h>
#define UART_QUEUE_SIZE_MAX UART_QUEUE_SIZE_SIDWRITE
#else
#define UART_QUEUE_SIZE_MAX UART_QUEUE_SIZE_MIDI
#endif

static_assert((UART_QUEUE_SIZE_MIDI & (UART_QUEUE_SIZE_MIDI - 1)) == 0, "UART_QUEUE_SIZE_MIDI must be a power of two");
static_assert((UART_QUEUE_SIZE_SIDWRITE & (UART_QUEUE_SIZE_SIDWRITE - 1)) == 0, "UART_QUEUE_SIZE_SIDWRITE must be a power of two");


/* Locals */
static const PIO uart_pio = pio2;
static volatile uart_mode_t uart_mode = UART_MODE_NONE;
static uart_rx_notify_t uart_notify = NULL;
static uint uart_offset;
static int uart_irq = -1;

/* Single producer (RX interrupt) single consumer byte queue */
static uint8_t uart_queue[UART_QUEUE_SIZE_MAX];
static uint32_t uart_queue_mask = (UART_QUEUE_SIZE_MIDI - 1);
static volatile uint32_t uart_queue_head = 0;  /* Written by RX interrupt only */
static volatile uint32_t uart_queue_tail = 0;  /* Written by consumer only */
static volatile uint32_t uart_last_rx_us = 0;  /* Time of last queued byte */
static volatile uint32_t uart_dropped = 0;     /* Bytes lost on a full queue */
static uint32_t uart_framing = 0;              /* Framing errors or breaks seen */
static volatile uint32_t uart_pause_depth = 0; /* Nested uart_rx_pause() calls */


/**
 * @brief Configure and start the PIO UART RX state machine on the given pin
 *
 * @param uint pin
 * @param uint baud
 */
static inline void uart_rx_program_init(uint pin, uint baud)
{
  pio_sm_set_consecutive_pindirs(uart_pio, UART_RX_SM, pin, 1, false);
  pio_gpio_init(uart_pio, pin);
  gpio_pull_up(pin);

  pio_sm_config uartrx_config = uart_rx_program_get_default_config(uart_offset);
  sm_config_set_in_pins(&uartrx_config, pin); /* for WAIT, IN */
  sm_config_set_jmp_pin(&uartrx_config, pin); /* for JMP */
  /* Shift to right, autopush disabled */
  sm_config_set_in_shift(&uartrx_config, true, false, 32);
  /* Deeper FIFO as we're not doing any TX */
  sm_config_set_fifo_join(&uartrx_config, PIO_FIFO_JOIN_RX);
  /* SM receives 1 bit per 8 execution cycles */
  float div = (float)clock_get_hz(clk_sys) / (float)(8u * baud);
  sm_config_set_clkdiv(&uartrx_config, div);
  /* Initialise and enable statemachine */
  pio_sm_init(uart_pio, UART_RX_SM, uart_offset, &uartrx_config);
  pio_sm_set_enabled(uart_pio, UART_RX_SM, true);
  return;
}

/**
 * @brief PIO RX FIFO interrupt handler
 *
 * Moves every byte in RX FIFO into byte queue. A full queue drops
 * and counts a byte. Calls mode notify callback when bytes were
 * queued.
 */
static void __not_in_flash_func(uart_rx_irq_func)(void)
{
  bool queued = false;
  while (!pio_sm_is_rx_fifo_empty(uart_pio, UART_RX_SM)) {
    /* Data is left-justified, take the uppermost byte */
    uint8_t rxdata = (uint8_t)(uart_pio->rxf[UART_RX_SM] >> 24);
    uint32_t head = uart_queue_head;
    if ((head - uart_queue_tail) > uart_queue_mask) {
      uart_dropped = uart_dropped + 1;
      continue;
    }
    uart_queue[head & uart_queue_mask] = rxdata;
    __dmb(); /* Store byte before publishing new head */
    uart_queue_head = (head + 1);
    queued = true;
  }
  if (queued) {
    uart_last_rx_us = time_us_32();
    if (uart_notify != NULL) uart_notify();
  }
  return;
}

/**
 * @brief Start receiver on pio2 SM0 in a mode
 *
 * Claims SM0 (fixed), loads uart_rx.pio, starts it on `pin` at `baud` and
 * enables RX-not-empty interrupt on calling core. Refuses when a
 * mode already runs or SM0 is taken.
 *
 * @param uart_mode_t mode, UART_MODE_MIDI or UART_MODE_SIDWRITE
 * @param uint pin, RX GPIO
 * @param uint baud, bit rate
 * @param uart_rx_notify_t notify, called from RX interrupt after bytes were queued, may be NULL
 * @return bool true when started
 */
bool uart_rx_start(uart_mode_t mode, uint pin, uint baud, uart_rx_notify_t notify)
{
  if (mode == UART_MODE_NONE || baud == 0 || pin >= NUM_BANK0_GPIOS) {
    usERR("[UART] Invalid start: mode %d pin %u baud %u\n", (int)mode, pin, baud);
    return false;
  }
  if (uart_mode != UART_MODE_NONE) {
    usERR("[UART] Receiver busy in mode %d, mode %d refused\n", (int)uart_mode, (int)mode);
    return false;
  }
  if (pio_sm_is_claimed(uart_pio, UART_RX_SM)) {
    usERR("[UART] pio2 SM%d already claimed\n", UART_RX_SM);
    return false;
  }

  /* Claim fixed state machine, load program */
  pio_sm_claim(uart_pio, UART_RX_SM);
  int offset = pio_add_program(uart_pio, &uart_rx_program);
  if (offset < 0) {
    pio_sm_unclaim(uart_pio, UART_RX_SM);
    usERR("[UART] No pio2 instruction space for uart_rx\n");
    return false;
  }
  uart_offset = (uint)offset;

  /* Find a free irq */
  int irq = pio_get_irq_num(uart_pio, 0);
  if (irq_get_exclusive_handler((uint)irq)) {
    irq++;
    if (irq_get_exclusive_handler((uint)irq)) {
      pio_remove_program_and_unclaim_sm(&uart_rx_program, uart_pio, UART_RX_SM, uart_offset);
      usERR("[UART] All pio2 IRQs are in use\n");
      return false;
    }
  }

  /* Reset queue and counters */
  uint32_t size = ((mode == UART_MODE_SIDWRITE) ? UART_QUEUE_SIZE_SIDWRITE : UART_QUEUE_SIZE_MIDI);
  if (size > UART_QUEUE_SIZE_MAX) size = UART_QUEUE_SIZE_MAX;
  uart_queue_mask = (size - 1);
  uart_queue_head = 0;
  uart_queue_tail = 0;
  uart_dropped = 0;
  uart_framing = 0;
  uart_pause_depth = 0;
  pio_interrupt_clear(uart_pio, UART_RX_FRAMING_IRQ);
  uart_last_rx_us = time_us_32();
  uart_notify = notify;
  uart_irq = irq;
  uart_mode = mode;

  /* Init uart rx program */
  uart_rx_program_init(pin, baud);

  /* Enable interrupt on calling core */
  irq_add_shared_handler((uint)irq, uart_rx_irq_func, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
  irq_set_enabled((uint)irq, true);
  const uint irq_index = (uint)(irq - pio_get_irq_num(uart_pio, 0)); /* Get index of the IRQ */
  pio_set_irqn_source_enabled(uart_pio, irq_index, pio_get_rx_fifo_not_empty_interrupt_source(UART_RX_SM), true);

  usNFO("[UART] RX on GPIO %u, %u baud, pio2 SM%d, mode %d\n", pin, baud, UART_RX_SM, (int)mode);
  return true;
}

/**
 * @brief Stop receiver, release SM0, program and interrupt
 */
void uart_rx_stop(void)
{
  if (uart_mode == UART_MODE_NONE) return;

  /* Disable interrupt */
  const uint irq_index = (uint)(uart_irq - pio_get_irq_num(uart_pio, 0)); /* Get index of the IRQ */
  pio_set_irqn_source_enabled(uart_pio, irq_index, pio_get_rx_fifo_not_empty_interrupt_source(UART_RX_SM), false);
  irq_set_enabled((uint)uart_irq, false);
  irq_remove_handler((uint)uart_irq, uart_rx_irq_func);

  /* Free resources, unload program */
  pio_sm_set_enabled(uart_pio, UART_RX_SM, false);
  pio_remove_program_and_unclaim_sm(&uart_rx_program, uart_pio, UART_RX_SM, uart_offset);

  uart_notify = NULL;
  uart_irq = -1;
  uart_queue_tail = uart_queue_head;
  uart_pause_depth = 0;
  uart_mode = UART_MODE_NONE;
  return;
}

/**
 * @brief Active receiver mode
 *
 * @return uart_mode_t UART_MODE_NONE when stopped
 */
uart_mode_t uart_rx_mode(void)
{
  return uart_mode;
}

/**
 * @brief Read oldest queued byte without removing it
 *
 * @param uint8_t *byte, receives byte
 * @return bool false when queue is empty
 */
bool uart_rx_peek(uint8_t *byte)
{
  uint32_t tail = uart_queue_tail;
  if (tail == uart_queue_head) return false;
  __dmb(); /* Read byte after seeing head */
  *byte = uart_queue[tail & uart_queue_mask];
  return true;
}

/**
 * @brief Remove and return oldest queued byte
 *
 * @param uint8_t *byte, receives byte
 * @return bool false when queue is empty
 */
bool uart_rx_pop(uint8_t *byte)
{
  uint32_t tail = uart_queue_tail;
  if (tail == uart_queue_head) return false;
  __dmb(); /* Read byte after seeing head */
  *byte = uart_queue[tail & uart_queue_mask];
  __dmb(); /* Release slot after read */
  uart_queue_tail = (tail + 1);
  return true;
}

/**
 * @brief Drop every queued byte, consumer side only
 */
void uart_rx_discard(void)
{
  uart_queue_tail = uart_queue_head;
  return;
}

/**
 * @brief Time of last queued byte
 *
 * @return uint32_t time_us_32() value, start time when nothing arrived yet
 */
uint32_t uart_rx_last_us(void)
{
  return uart_last_rx_us;
}

/**
 * @brief Bytes dropped on a full queue since start
 *
 * @return uint32_t count
 */
uint32_t uart_rx_dropped(void)
{
  return uart_dropped;
}

/**
 * @brief Check and clear sticky framing flag of uart_rx.pio, return total
 *
 * @note call from consumer only, several errors between two calls count once
 * @return uint32_t framing errors or breaks seen since start
 */
uint32_t uart_rx_poll_framing(void)
{
  if ((uart_mode != UART_MODE_NONE) && pio_interrupt_get(uart_pio, UART_RX_FRAMING_IRQ)) {
    pio_interrupt_clear(uart_pio, UART_RX_FRAMING_IRQ);
    uart_framing++;
  }
  return uart_framing;
}

/**
 * @brief Halt receiver SM and mask its RX interrupt source, nesting safe
 *
 * Register writes only, atomic set/clear on shared pio2 registers. No-op
 * while receiver is stopped. Queued bytes stay, consumer decides.
 *
 * @note call right before a flash erase or program, no logging
 */
void uart_rx_pause(void)
{
  if (uart_mode == UART_MODE_NONE) return;
  uint32_t ints = save_and_disable_interrupts();
  uint32_t depth = uart_pause_depth;
  uart_pause_depth = (depth + 1);
  if (depth == 0) {
    const uint irq_index = (uint)(uart_irq - pio_get_irq_num(uart_pio, 0)); /* IRQ index */
    pio_set_irqn_source_enabled(uart_pio, irq_index, pio_get_rx_fifo_not_empty_interrupt_source(UART_RX_SM), false);
    hw_clear_bits(&uart_pio->ctrl, (1u << (PIO_CTRL_SM_ENABLE_LSB + UART_RX_SM)));
  }
  restore_interrupts(ints);
  return;
}

/**
 * @brief Restart receiver SM after uart_rx_pause(), nesting safe
 *
 * Last matching call clears RX FIFO, debug and framing flags, restarts SM
 * at program start to wait for a fresh start bit, unmasks RX interrupt
 * source and enables SM. Unbalanced calls are ignored.
 *
 * @note call right after a flash erase or program, no logging
 */
void uart_rx_resume(void)
{
  if (uart_mode == UART_MODE_NONE) return;
  uint32_t ints = save_and_disable_interrupts();
  uint32_t depth = uart_pause_depth;
  if (depth != 0) {
    uart_pause_depth = (depth - 1);
    if (depth == 1) {
      pio_sm_clear_fifos(uart_pio, UART_RX_SM);
      uart_pio->fdebug = (((1u << PIO_FDEBUG_RXUNDER_LSB) | (1u << PIO_FDEBUG_RXSTALL_LSB)) << UART_RX_SM);
      pio_sm_restart(uart_pio, UART_RX_SM);
      pio_sm_clkdiv_restart(uart_pio, UART_RX_SM);
      pio_sm_exec(uart_pio, UART_RX_SM, pio_encode_jmp(uart_offset));
      pio_interrupt_clear(uart_pio, UART_RX_FRAMING_IRQ);
      const uint irq_index = (uint)(uart_irq - pio_get_irq_num(uart_pio, 0)); /* IRQ index */
      pio_set_irqn_source_enabled(uart_pio, irq_index, pio_get_rx_fifo_not_empty_interrupt_source(UART_RX_SM), true);
      hw_set_bits(&uart_pio->ctrl, (1u << (PIO_CTRL_SM_ENABLE_LSB + UART_RX_SM)));
    }
  }
  restore_interrupts(ints);
  return;
}

#ifdef USE_PIO_UART
/**
 * @brief Initialise PIO UART SID write receiver on PIOUART_RX
 *
 * @note call on core 1, RX interrupt and async worker run there
 */
void init_uart(void)
{
  uart_sidwrites_init();
  return;
}
#endif /* USE_PIO_UART */


#endif /* PICO_RP2350 */
