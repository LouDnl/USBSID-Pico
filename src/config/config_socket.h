/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * config_socket.h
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

#ifndef _USBSID_CONFIG_SOCKET_H_
#define _USBSID_CONFIG_SOCKET_H_
#pragma once

#ifdef __cplusplus
  extern "C" {
#endif

/* Project includes required for this header */
#include <config.h>
#include <usbsid_constants.h>


/* Functions from config_socket.c */
void        set_socketconfig_logging(bool enabled);
ConfigError validate_config(void);
void        socket_config_fallback(void);
uint8_t     get_numsids(void);
int         verify_fmopl_sidno(void);
bool        set_fmopl_sidno(int sidno);
bool        fmopl_sid1_refused(const Socket *socket, int socket_num);
bool        fmopl_sid1_clear(void);
void        apply_fmopl_config(RuntimeCFG *rt);
void        apply_preset_wrapper(SocketPreset preset);
void        flip_sockets(void);
void        apply_sid_addresses(void);
void        revive_readdressed_sids(void);
ConfigError apply_detection_results(const DetectionResult *det);
ConfigError verify_socket_detection_results(const DetectionResult *det);
Socket      default_socket(int id);
ConfigError detect_socket_change(void);
void        apply_socket_config_voltages(void);
void        verify_socket_config(void);

#ifdef __cplusplus
  }
#endif

#endif /* _USBSID_CONFIG_SOCKET_H_ */
