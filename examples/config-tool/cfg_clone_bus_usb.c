/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone_bus_usb.c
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
 * Bus adapter over the driver C API. Writes and delays go out with one
 * synchronous bulk transfer each (sendcommand_USBSID). A read is one
 * readtimeout_USBSID call: the reply wait is bounded to CLONE_USB_READ_MS and
 * a timeout, a transport error or a closed port returns CLONE_BUS_READ_TIMEOUT.
 * Request packets are sent with the driver default timeout (no time
 * limit on Linux and Windows), only reply waits are bounded.
 */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <time.h>
#include "cfg_clone_bus.h"
#include "USBSIDInterface.h"

#define CLONE_USB_READ_MS  500  /* Reply wait of one bus read */

static int usb_ready(const CloneUsbBus *bus)
{
  return bus != NULL && bus->us != NULL && bus->ack == CLONE_ACK_OK;
}

static int usb_send(CloneUsbBus *bus, const uint8_t *frame, size_t len)
{
  return sendcommand_USBSID(bus->us, frame, len) == (int)len ? 0 : -1;
}

int cfg_clone_usb_begin(CloneUsbBus *bus, void *us)
{
  unsigned char reply[1] = { 0xFF };
  if (bus == NULL) return CLONE_ACK_UNKNOWN;
  bus->us = us;
  bus->ack = CLONE_ACK_NOREPLY;
  if (us == NULL) return bus->ack;
  if (sendconfig_USBSID(us, READ_CONFIGACK, 0, 0, 0, 0) != 6) return bus->ack;
  if (readresponse_USBSID(us, reply, 1) != 1) return bus->ack;
  bus->ack = (reply[0] == 0) ? CLONE_ACK_OK : CLONE_ACK_PENDING;
  return bus->ack;
}

static int usb_write_batch(void *ctx, const CloneBusItem *items, size_t count)
{
  CloneUsbBus *bus = ctx;
  uint8_t frame[CLONE_BUS_MAX_FRAME];
  size_t len;
  if (!usb_ready(bus)) return -1;
  len = cfg_clone_encode_writes(items, count, frame, sizeof frame);
  if (len == 0) return -1;
  return usb_send(bus, frame, len);
}

static int usb_delay(void *ctx, uint16_t cycles)
{
  CloneUsbBus *bus = ctx;
  uint8_t frame[CLONE_BUS_MAX_FRAME];
  size_t len;
  if (!usb_ready(bus)) return -1;
  len = cfg_clone_encode_delay(cycles, frame);
  return usb_send(bus, frame, len);
}

static int usb_read(void *ctx, uint8_t addr, uint16_t cycles)
{
  CloneUsbBus *bus = ctx;
  uint8_t value = 0;
  if (!usb_ready(bus)) return CLONE_BUS_READ_ERROR;
  if (cycles > 0 && usb_delay(ctx, cycles) != 0) return CLONE_BUS_READ_ERROR;
  if (readtimeout_USBSID(bus->us, addr, &value, CLONE_USB_READ_MS) != 0) return CLONE_BUS_READ_TIMEOUT;
  return value;
}

static int usb_sleep(void *ctx, uint32_t ms)
{
  struct timespec ts;
  if (!usb_ready(ctx)) return -1;
  ts.tv_sec = (time_t)(ms / 1000);
  ts.tv_nsec = (long)(ms % 1000) * 1000000L;
  while (nanosleep(&ts, &ts) != 0) {
    if (errno != EINTR) return -1;  /* Resume after a signal only */
  }
  return 0;
}

/* Every write is sent synchronously, nothing is queued on the host */
static int usb_flush(void *ctx)
{
  return usb_ready(ctx) ? 0 : -1;
}

const CloneBusOps * cfg_clone_usb_ops(void)
{
  static const CloneBusOps ops = {
    usb_write_batch, usb_read, usb_delay, usb_sleep, usb_flush, NULL
  };
  return &ops;
}
