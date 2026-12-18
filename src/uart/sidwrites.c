/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * uart/sidwrites.c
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
#include "pico/async_context_threadsafe_background.h"
#include <usbsid.h>
#include <gpio_defs.h> /* Undefines USE_PIO_UART on PCB v1.5+ */
#include <vu.h>
#include <bus.h>
#include <sid.h>
#include <uart.h>
#include <uart/sidwrites.h>
#include <logging.h>

#if defined(USE_PIO_UART) && PICO_RP2350


/* Locals */
static size_t bytes_per_rxpacket = 8; /* Initial size = init packet */
static size_t bytes_rxed = 0; /* Counter for incoming bytes */

/* Pre declarations */
static void async_worker_func(async_context_t *async_context, async_when_pending_worker_t *worker);
/* An async context is notified by the irq to "do some work" */
static async_context_threadsafe_background_t async_context;
static async_when_pending_worker_t worker = { .do_work = async_worker_func };


/**
 * @brief RX interrupt notify: wake async worker
 */
static void sidwrites_notify(void)
{
  /* Tell the async worker that there are some characters waiting for us */
  async_context_set_work_pending(&async_context.core, &worker);
  return;
}

/**
 * @brief Async worker that drains received UART bytes and dispatches them as SID writes
 *
 * Invoked when RX interrupt signals pending work. Pulls bytes out of
 * UART byte queue into uart_buffer. A run of two adjacent 0xFF bytes anywhere in
 * the first 4 buffer positions is treated as a reset marker and returns the
 * receiver to its 8-byte initial packet size. Otherwise, once a full packet
 * has been received it is either applied as a cycled_write_operation (2-byte
 * or 4-byte packets: register/value, optionally with an explicit cycle
 * count) or, for 8-byte packets matching the {FF EE DD .. DD EE FF}
 * initiator pattern, used to reconfigure bytes_per_rxpacket for subsequent
 * packets.
 *
 * @note bytes_per_rxpacket currently cannot be reset back to 8 without a restart
 *
 * @param async_context_t * async_context (unused)
 * @param async_when_pending_worker_t * worker (unused)
 */
static void async_worker_func(__unused async_context_t *async_context, __unused async_when_pending_worker_t *worker)
{ /* TODO: Finish */
  set_vu_action(); /* Keep that shiny Vu blinking! */
  dtype = uart;
  if (offload_ledrunner == false) bytes_rxed = 0;
  offload_ledrunner = true;
  while (uart_rx_pop(&uart_buffer[bytes_rxed])) {
    // usDBG("[%d/%d] %02X $%02X:%02X\n",i,bytes_per_rxpacket,uart_buffer[0],uart_buffer[1],uart_buffer[2]);
    if ((uart_buffer[0] == 0xFF && uart_buffer[1] == 0xFF)
        || (uart_buffer[1] == 0xFF && uart_buffer[2] == 0xFF)
        || (uart_buffer[2] == 0xFF && uart_buffer[3] == 0xFF)) {
      usDBG("[UART CONFIG] RESET\n");
      memset(uart_buffer, 0, 8);
      bytes_per_rxpacket = 8;
      bytes_rxed = 0;
      set_receivedata(false);
      dtype = ntype;
      offload_ledrunner = false;
      /* reset_sid(); */
      return;
    }
    if ((bytes_per_rxpacket == 2) && (bytes_rxed == (bytes_per_rxpacket - 1))) {
      cycled_write_operation(uart_buffer[0], uart_buffer[1], 6);
      memset(uart_buffer, 0, 2);
      bytes_rxed = 0;
    } else if ((bytes_per_rxpacket == 4) && (bytes_rxed == (bytes_per_rxpacket - 1))) {
      cycled_write_operation(uart_buffer[0], uart_buffer[1], (uart_buffer[2] << 8 | uart_buffer[3]));
      memset(uart_buffer, 0, 4);
      bytes_rxed = 0;
    } else if ((bytes_per_rxpacket == 8) && (bytes_rxed == (bytes_per_rxpacket - 1))) {
      /* ISSUE: At the moment a restart is required to reset back to packet size 8 */
      if (uart_buffer[0] == 0xFF
        && uart_buffer[1] == 0xEE
        && uart_buffer[2] == 0xDD
        && uart_buffer[5] == 0xDD
        && uart_buffer[6] == 0xEE
        && uart_buffer[7] == 0xFF) { /* Receiving initiator packet */
        size_t req = (size_t)(uart_buffer[3] << 8 | uart_buffer[4]);
        if ((req == 0) || (req >= MAX_BUFFER_SIZE)) { /* Keep written index req inside uart_buffer */
          usERR("[UART CONFIG] BYTES PER PACKET %u refused, max %u, kept %u\n",
            (unsigned)req, (unsigned)(MAX_BUFFER_SIZE - 1), (unsigned)bytes_per_rxpacket);
        } else {
          bytes_per_rxpacket = req;
          usDBG("[UART CONFIG] BYTES PER PACKET SET TO %u\n", (unsigned)bytes_per_rxpacket);
        }
        memset(uart_buffer, 0, 8);
        bytes_rxed = 0;
      }
    } else if (bytes_rxed <= (bytes_per_rxpacket - 1)) {
      bytes_rxed++;
    }
  }
  return;
}

/**
 * @brief Set up the threadsafe background async context and register the pending-work worker
 *
 * @note panics if the async context cannot be initialised
 */
static void init_async(void)
{
  /* Setup an async context and worker to perform work when needed */
  if (!async_context_threadsafe_background_init_with_defaults(&async_context)) {
      panic("failed to setup context");
  }
  async_context_add_when_pending_worker(&async_context.core, &worker);
  return;
}

/**
 * @brief Start PIO UART SID write receiver
 *
 * Sets up async context/worker, then starts UART core in SID write
 * mode on PIOUART_RX with worker as notify callback.
 */
void uart_sidwrites_init(void)
{
  /* Explicitely set bytes_per_rxpacket to 8 at start for potential compiler zeroing issue */
  bytes_per_rxpacket = 8;
  bytes_rxed = 0;

  /* Setup an async context and worker to perform work when needed */
  init_async();

  /* Claim pio2 SM0, load RX program, enable its IRQ on this core */
  if (!uart_rx_start(UART_MODE_SIDWRITE, PIOUART_RX, FFIN_FAST_BAUD_RATE, sidwrites_notify)) {
    usERR("[UART] SID write receiver not started\n");
    async_context_remove_when_pending_worker(&async_context.core, &worker);
    async_context_deinit(&async_context.core);
  }
  return;
}

/**
 * @brief Tear down PIO UART SID write receiver
 *
 * Stops UART core (interrupt, program, state machine), removes
 * async worker and deinitialises async context.
 *
 * @note implementation incomplete (TODO), currently unused
 */
void __us_unused deinit_uart(void)
{
  // /* Echo characters received from PIO to the console */
  // while (counter < MAX_COUNTER || work_done) {
  //     // Note that we could just sleep here as we're using "threadsafe_background" that uses a low priority interrupt
  //     // But if we changed to use a "polling" context that wouldn't work. The following works for both types of context.
  //     // When using "threadsafe_background" the poll does nothing. This loop is just preventing main from exiting!
  //     work_done = false;
  //     async_context_poll(&async_context.core);
  //     async_context_wait_for_work_ms(&async_context.core, 2000);
  // }

  if (uart_rx_mode() != UART_MODE_SIDWRITE) return;
  uart_rx_stop();

  async_context_remove_when_pending_worker(&async_context.core, &worker);
  async_context_deinit(&async_context.core);

  return;
}


#endif /* USE_PIO_UART && PICO_RP2350 */
