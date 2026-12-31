/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_usbsid.c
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

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wincompatible-pointer-types"
#define _POSIX_C_SOURCE 200809L
#include <unistd.h>
#include <stdlib.h>
#include <errno.h>  // `errno`
#include <stdint.h> // `UINT64_MAX`
#include <stdio.h>  // `printf()`
#include <string.h> // `strerror(errno)`
#include <ctype.h>
#include <limits.h> // `INT_MAX`
#include <stdbool.h>
#include <time.h>
#include "USBSIDInterface.h"
// #include "USBSIDManagerInterface.h"

#include "inih/ini.h"
#include "cfg_usbsid.h"
#include "cfg_skpico.h"
#include "cfg_clone.h"
#include "cfg_clone_fmopl.h"
#include "macros.h"

/**
 * Compile from config-tool directory, links USBSID-Pico-driver:
 * cmake -S . -B build && cmake --build build
 */



/* Mommy's little helpers */
void teardown_wait(void)
{
  /* 100 milliseconds setup */
  struct timespec delay = {
      .tv_sec = 0,
      .tv_nsec = 100000000 /* 100 million nanoseconds = 100ms */
  };
  nanosleep(&delay, NULL);
  return;
}

bool startsWith(const char *str, const char *prefix)
{
  return (strncmp(str, prefix, strlen(prefix)) == 0);
}


/* -----USBSID-Pico------ */

/* Return the clockrates[] index of a rate in Hz, else 666 */
int clockspeed_n(int value)
{
  for (size_t i = 0; i < count_of(clockrates); i++) {
    if (value == (int)clockrates[i]) {
      return (int)i;
    }
  }
  return 666;
}

/* Return the index of value in first count names, else 666 */
int value_position(const char * value, const char ** array, size_t count)
{
  for (size_t p = 0; p < count; p++) {
    if (strcmp(value, array[p]) == 0) {
      return (int)p;
    }
  }
  return 666;
}

/* Exit codes, same values as CFG_CLONE_EXIT_* */
enum {
  CFG_EXIT_FAIL  = 1,  /* Board or transport failure */
  CFG_EXIT_USAGE = 2,  /* Usage error or refused */
};

static int cfg_exit_code = 0;  /* 0 done or help, else a CFG_EXIT_* code */

/* Record a failure, first one sets the exit code */
static void cfg_fail(int code)
{
  if (cfg_exit_code == 0) cfg_exit_code = code;
}

/* True when the option at argv[idx - 1] has no value, reports a usage error */
static bool value_missing(char **argv, int idx)
{
  if (argv[idx] != NULL) return false;
  printf("%s requires a value\n", argv[idx - 1]);
  cfg_fail(CFG_EXIT_USAGE);
  return true;
}

/* True when arg is one of the names in a NULL terminated list */
static bool arg_in(const char *arg, const char * const *list)
{
  for (; *list != NULL; list++) {
    if (!strcmp(arg, *list)) return true;
  }
  return false;
}

/* Socket number of a '-sock' value, 0 for anything but "1" or "2" */
static int socket_number(const char *arg)
{
  if (!strcmp(arg, "1")) return 1;
  if (!strcmp(arg, "2")) return 2;
  return 0;
}

/**
 * @brief: Values a '-command' frame needs, the command byte included. Matches
 *   the bytes firmware reads for such a frame.
 *
 */
static int command_min_args(uint8_t cmd)
{
  if (cmd == 0xFF) return 6;               /* 0xFF and the 5 byte frame */
  if (cmd == 0xFE) return 4;               /* 0xFE, register, two values */
  if (cmd == 0xC4) return 4;               /* Register, cycles */
  if (cmd == 0xC5) return 3;               /* Cycles */
  if (cmd >= 0xC0) return 1;               /* Other commands */
  if ((cmd & 0xC0) == 0x40) return 2;      /* Read, at least one register */
  if (cmd == 0x80) return 5;               /* Register, value, cycles */
  if ((cmd & 0x3F) == 0) return 3;         /* Register, value */
  return 1 + (cmd & 0x3F);                 /* Batch write payload */
}

static bool ini_refused = false;  /* The ini file holds a refused value */

/* Warn about an ini value and refuse the import */
static void ini_refuse(const char * section, const char * name, const char * value)
{
  printf("Warning: [%s] %s: unknown value '%s'\n", section, name, value);
  ini_refused = true;
}

/* Look up an ini value, refuse the import when unknown */
static int ini_position(const char * section, const char * name, const char * value,
                        const char ** array, size_t count)
{
  const int p = value_position(value, array, count);
  if (p == 666) ini_refuse(section, name, value);
  return p;
}

/* Parse a whole decimal ini value, false for anything else */
static bool ini_number(const char * value, long * number)
{
  char * end;
  *number = strtol(value, &end, 10);
  return (end != value && *end == '\0');
}

static int import_ini(void* user, const char* section, const char* name, const char* value)
{
  int p = 0;
  Config* ini_config = (Config*)user;
  #define MATCH(s, n) strcmp(section, s) == 0 && strcmp(name, n) == 0
  #define POSITION(a) ini_position(section, name, value, a, count_of(a))
  /* Clockrate */
  if (MATCH("General", "clock_rate")) {
    long rate;
    if (ini_number(value, &rate) && rate >= 0 && rate <= INT_MAX && clockspeed_n((int)rate) != 666) {
      ini_config->clock_rate = (int)rate;
    } else {
      ini_refuse(section, name, value);
    }
  }
  if (MATCH("General", "lock_clockrate")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->lock_clockrate = p;
  }

  /* SocketOne */
  if (MATCH("socketOne", "chiptype")) {
    p = POSITION(chiptypes);
    if (p != 666) ini_config->socketOne.chiptype = p;
  }
  if (MATCH("socketOne", "sid1type")) {
    p = POSITION(sidtypes);
    if (p != 666) ini_config->socketOne.sid1.type = p;
  }
  if (MATCH("socketOne", "sid2type")) {
    p = POSITION(sidtypes);
    if (p != 666) ini_config->socketOne.sid2.type = p;
  }
  if (MATCH("socketOne", "enabled")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->socketOne.enabled = p;
  }
  if (MATCH("socketOne", "dualsid")) {
    p = POSITION(enabled);
    if (p != 666) ini_config->socketOne.dualsid = p;
  }

  /* SocketTwo */
  if (MATCH("socketTwo", "chiptype")) {
    p = POSITION(chiptypes);
    if (p != 666) ini_config->socketTwo.chiptype = p;
  }
  if (MATCH("socketTwo", "sid1type")) {
    p = POSITION(sidtypes);
    if (p != 666) ini_config->socketTwo.sid1.type = p;
  }
  if (MATCH("socketTwo", "sid2type")) {
    p = POSITION(sidtypes);
    if (p != 666) ini_config->socketTwo.sid2.type = p;
  }
  if (MATCH("socketTwo", "enabled")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->socketTwo.enabled = p;
  }
  if (MATCH("socketTwo", "dualsid")) {
    p = POSITION(enabled);
    if (p != 666) ini_config->socketTwo.dualsid = p;
  }

  /* Mirroring, flipping and mixing ;) */
  if (MATCH("Features", "mirrored")
     || MATCH("socketTwo", "act_as_one")) { /* Backwards compatibility */
    p = POSITION(truefalse);
    if (p != 666) ini_config->mirrored = p;
  }
  if (MATCH("Features", "flipped")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->flipped = p;
  }
  if (MATCH("Features", "mixed")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->mixed = p;
  }
  if (MATCH("Features", "rx_ring")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->rx_ring = p;
  }
  if (MATCH("Features", "inband")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->inband = p;
  }

  /* LED */
  if (MATCH("LED", "enabled")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->LED.enabled = p;
  }
  if (MATCH("LED", "idle_breathe")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->LED.idle_breathe = p;
  }

  /* RGBLED */
  if (MATCH("RGBLED", "enabled")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->RGBLED.enabled = p;
  }
  if (MATCH("RGBLED", "idle_breathe")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->RGBLED.idle_breathe = p;
  }
  if (MATCH("RGBLED", "brightness")) {
    long number;
    if (ini_number(value, &number) && number >= 0 && number <= 255) {
      ini_config->RGBLED.brightness = (int)number;
    } else {
      ini_refuse(section, name, value);
    }
  }
  if (MATCH("RGBLED", "sid_to_use")) {
    long number;
    const bool valid = ini_number(value, &number);
    if (valid && number >= 1 && number <= 4) {
      ini_config->RGBLED.sid_to_use = (int)number;
    } else if (!valid || (number != 0 && number != -1 && number != 255)) {
      /* 0, -1 and 255 mean off, exported by boards without RGB LED */
      ini_refuse(section, name, value);
    }
  }

  /* FMOpl */
  if (MATCH("FMOPL", "enabled")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->FMOpl.enabled = p;
  }

  /* Audio switch (v1.3+) */
  if (MATCH("Audioswitch", "set_to")) {
    p = POSITION(mono_stereo);
    if (p != 666) ini_config->stereo_en = p;
  }
  if (MATCH("Audioswitch", "lock_audio_switch")) {
    p = POSITION(truefalse);
    if (p != 666) ini_config->lock_audio_sw = p;
  }

  if (debug == 1) {
    printf("SECTION: %s NAME: %s VALUE: %s\n", section, name, value);
  }
  return 1;
}

/* Write the comment listing every chip type */
static void write_ini_chiptypes(FILE * f)
{
  fprintf(f, "; Possible chiptypes: %s", chiptypes[0]);
  for (size_t i = 1; i < count_of(chiptypes); i++) {
    fprintf(f, ", %s", chiptypes[i]);
  }
  fprintf(f, "\n");
}

void write_config_ini(Config * config, char * filename)
{
  FILE *f = fopen( filename, "wb" );
  if (f != NULL) {
    fprintf(f, "[General]\n");
    fprintf(f, "; Version is for reference only\n");
    fprintf(f, "version = v%s\n", (project_version[0] == 0 ? "0.0.0-DEFAULT.19000101" : project_version + 1));
    fprintf(f, "; Possible clockrates: %d, %d, %d, %d, %d\n", DEFAULT, PAL, NTSC, DREAN, NTSC2);
    fprintf(f, "clock_rate = %d\n", config->clock_rate);
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "lock_clockrate = %s\n", truefalse[config->lock_clockrate]);
    fprintf(f, "\n");

    fprintf(f, "[socketOne]\n");
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "enabled = %s\n", truefalse[config->socketOne.enabled]);
    fprintf(f, "; Possible options: %s, %s\n", enabled[0], enabled[1]);
    fprintf(f, "dualsid = %s\n", enabled[config->socketOne.dualsid]);
    write_ini_chiptypes(f);
    fprintf(f, "chiptype = %s\n", chiptypes[config->socketOne.chiptype]);
    fprintf(f, "; Possible sidtypes: %s, %s, %s, %s, %s\n",
            sidtypes[0], sidtypes[1], sidtypes[2],
            sidtypes[3], sidtypes[4]);
    fprintf(f, "sid1type = %s\n", sidtypes[config->socketOne.sid1.type]);
    fprintf(f, "sid2type = %s\n", sidtypes[config->socketOne.sid2.type]);
    fprintf(f, "\n");

    fprintf(f, "[socketTwo]\n");
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "enabled = %s\n", truefalse[config->socketTwo.enabled]);
    fprintf(f, "; Possible options: %s, %s\n", enabled[0], enabled[1]);
    fprintf(f, "dualsid = %s\n", enabled[config->socketTwo.dualsid]);
    write_ini_chiptypes(f);
    fprintf(f, "chiptype = %s\n", chiptypes[config->socketTwo.chiptype]);
    fprintf(f, "; Possible sidtypes: %s, %s, %s, %s, %s\n",
            sidtypes[0], sidtypes[1], sidtypes[2],
            sidtypes[3], sidtypes[4]);
    fprintf(f, "sid1type = %s\n", sidtypes[config->socketTwo.sid1.type]);
    fprintf(f, "sid2type = %s\n", sidtypes[config->socketTwo.sid2.type]);
    fprintf(f, "\n");

    fprintf(f, "[Features]\n");
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "mirrored = %s\n", truefalse[config->mirrored]);
    fprintf(f, "flipped  = %s\n", truefalse[config->flipped]);
    fprintf(f, "mixed    = %s\n", truefalse[config->mixed]);
    fprintf(f, "; USB RX ringbuffer\n");
    fprintf(f, "rx_ring  = %s\n", truefalse[config->rx_ring]);
    fprintf(f, "; In-band config mode (firmware 0.9.1+), needed for C64 config PRG over SID registers\n");
    fprintf(f, "; While on, any SID tune or program can change board config\n");
    fprintf(f, "inband   = %s\n", truefalse[config->inband]);
    fprintf(f, "\n");

    fprintf(f, "[LED]\n");
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "enabled = %s\n", truefalse[config->LED.enabled]);
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "idle_breathe = %s\n", truefalse[config->LED.idle_breathe]);
    fprintf(f, "\n");

    fprintf(f, "[RGBLED]\n");
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "enabled = %s\n", truefalse[config->RGBLED.enabled]);
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "idle_breathe = %s\n", truefalse[config->RGBLED.idle_breathe]);
    fprintf(f, "; Possible brightness values 0 ~ 255\n");
    fprintf(f, "brightness = %d\n", config->RGBLED.brightness);
    fprintf(f, "; Possible sids to use are 1, 2, 3 or 4\n");
    fprintf(f, "sid_to_use = %d\n", config->RGBLED.sid_to_use);
    fprintf(f, "\n");

    fprintf(f, "[FMOPL]\n");
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "enabled = %s\n", truefalse[config->FMOpl.enabled]);
    fprintf(f, "\n");

    fprintf(f, "[Audioswitch]\n");
    fprintf(f, "; Possible options: %s, %s\n", mono_stereo[0], mono_stereo[1]);
    fprintf(f, "set_to = %s\n", mono_stereo[config->stereo_en]);
    fprintf(f, "; Possible options: %s, %s\n", truefalse[0], truefalse[1]);
    fprintf(f, "lock_audio_switch = %s\n", truefalse[config->lock_audio_sw]);
    fprintf(f, "\n");
    fclose(f);
  } else {
    fprintf(stderr, "Error writing config file: %s\n", filename);
    cfg_fail(CFG_EXIT_USAGE);
  };
}


/* -----USBSID-Pico------ */

void usbsid_close(void)
{
  printf("Closing USBSID-Pico\n");
  teardown_wait();
  if (us != NULL)
    close_USBSID(us);
  us = NULL;
  usid_dev = -1;
  return;
}

int usbsid_init(void)
{
  if (us != NULL) {
    close_USBSID(us);
    us = NULL;
  }

  us = create_USBSID();
  if (us == NULL) {
    fprintf(stderr, "Error creating USBSID-Pico driver instance\n");
    rc = -1;
    return rc;
  }

  /* Board selected by usbsid_enumerate_boards(), serial survives a reboot or replug */
  if (target_serial[0] != '\0')
    settargetserial_USBSID(us, target_serial);
  else
    settargetindex_USBSID(us, target_index);

  /* Passive: no mute, bus clear or clock query on open */
  setpassive_USBSID(us, true);
  if (init_USBSID(us, false, false) < 0 || !portisopen_USBSID(us)) {
    fprintf(stderr, "Error finding USB device\n");
    close_USBSID(us);
    us = NULL;
    usid_dev = -1;
    rc = -1;
    return rc;
  }

  usid_dev = 0;
  rc = 0;
  return usid_dev;
}

/**
 * @brief: Case insensitive string compare, serials are uppercase hex.
 *
 * @param a: first NUL terminated string
 * @param b: second NUL terminated string
 * @return: true when equal ignoring case
 */
static bool str_ieq(const char *a, const char *b)
{
  while (*a && *b) {
    if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
    a++; b++;
  }
  return (*a == *b);
}

/**
 * @brief: Print one enumerated board line.
 *
 * @param i: board index in enumerate_USBSID() order
 * @param d: board info
 */
static void print_board(int i, const USBSIDdevinfo *d)
{
  printf("  board %d: serial %s @ bus=%u port=", i,
        d->serial[0] ? d->serial : "<unreadable>", d->bus);
  for (int p = 0; p < d->port_path_len; p++)
    printf(p ? ".%u" : "%u", d->port_path[p]);
  printf("\n");
}

/**
 * @brief: Enumerate attached boards and select the one usbsid_init() opens.
 *
 * @param print_output: print every board found
 * @param board: -b/--board value, board index or serial, NULL selects the first board
 * @return: 0 on success, 1 on failure or no matching board
 */
int usbsid_enumerate_boards(bool print_output, const char *board)
{
  /* 1st call: count only (NULL + 0 allowed) */
  int n = enumerate_USBSID(NULL, 0);
  if (n < 0) { fprintf(stderr, "board enumeration failed\n"); return 1; }
  if (n == 0) { fprintf(stderr, "no USBSID-Pico boards found\n"); return 1; }

  USBSIDdevinfo *devs = calloc((size_t)n, sizeof *devs);
  if (!devs) return 1;

  /* 2nd call: fill. Return can exceed capacity if a board was plugged in between */
  int got = enumerate_USBSID(devs, n);
  if (got < 0) { fprintf(stderr, "board enumeration failed\n"); free(devs); return 1; }
  if (got > n) got = n;
  if (got == 0) { fprintf(stderr, "no USBSID-Pico boards found\n"); free(devs); return 1; }

  if (print_output) {
    for (int i = 0; i < got; i++) print_board(i, &devs[i]);
  }

  /* Resolve the requested board, serial match wins over index */
  int sel = -1;
  if (board == NULL) {
    sel = 0;
  } else {
    for (int i = 0; i < got; i++) {
      if (devs[i].serial[0] && str_ieq(devs[i].serial, board)) { sel = i; break; }
    }
    if (sel < 0 && board[0] != '\0') {
      char *end = NULL;
      long idx = strtol(board, &end, 10);
      if (*end == '\0' && idx >= 0 && idx < got) sel = (int)idx;
    }
  }

  if (sel < 0) {
    fprintf(stderr, "No board matches '%s', available boards:\n", board);
    for (int i = 0; i < got; i++) print_board(i, &devs[i]);
    free(devs);
    return 1;
  }

  /* Prefer the serial for opening, fall back to the index when unreadable */
  target_index = sel;
  memset(target_serial, 0, sizeof target_serial);
  if (devs[sel].serial[0])
    snprintf(target_serial, sizeof target_serial, "%s", devs[sel].serial);

  free(devs);
  return 0;
}

/**
 * @brief: Take -b=/--board= out of argv, keeping argv[argc] NULL.
 *
 * @param argc: argument count, decremented when the option is removed
 * @param argv: argument vector, option removed in place
 * @param board: receives the value after '=', untouched when absent
 * @return: 0 when absent, 1 when found, -1 when given without a value
 */
static int take_board_arg(int *argc, char **argv, const char **board)
{
  for (int i = 1; i < *argc; i++) {
    const char *val = NULL;
    if (startsWith(argv[i], "-b=")) val = argv[i] + 3;
    else if (startsWith(argv[i], "--board=")) val = argv[i] + 8;
    else if (!strcmp(argv[i], "-b") || !strcmp(argv[i], "--board")) return -1;
    else continue;

    if (*val == '\0') return -1;
    *board = val;
    for (int j = i; j < *argc; j++) argv[j] = argv[j + 1];
    (*argc)--;
    return 1;
  }
  return 0;
}


/* -----USBSID-Pico------ */

void write_chars(unsigned char * data, int size)
{
  if (sendcommand_USBSID(us, data, (size_t)size) < 0) {
    fprintf(stderr, "Error while sending char\n");
    cfg_fail(CFG_EXIT_FAIL);
  }
}

int read_chars(unsigned char * data, int size)
{
  int got = readresponse_USBSID(us, data, (size_t)size);
  if (got < 0) {
    fprintf(stderr, "Error while waiting for char\n");
    cfg_fail(CFG_EXIT_FAIL);
    return -1;
  }
  if (got == 0) cfg_fail(CFG_EXIT_FAIL);
  return got;
}


/* -----USBSID-Pico------ */

void write_command(uint8_t command)
{
  command_buffer[0] |= command;
  // if (command == RESET_SID) command_buffer[1] = 0x1;
  write_chars(command_buffer, 3);
}

void write_config_command(uint8_t a, uint8_t b, uint8_t c, uint8_t d, uint8_t e)
{
  config_buffer[1] = a;
  config_buffer[2] = b;
  config_buffer[3] = c;
  config_buffer[4] = d;
  config_buffer[5] = e;
  write_chars(config_buffer, 6);
  return;
}

void apply_config(void)
{
  write_config_command(APPLY_CONFIG,0x0,0x0,0x0,0x0);
  return;
}

void save_config(int reboot)
{
  write_config_command((reboot == 1)?SAVE_CONFIG:SAVE_NORESET,0x0,0x0,0x0,0x0);
  return;
}

void read_version(uint8_t cmd, int print_version);

/* True when the firmware version is newer than v0.8.1 (USB RX ringbuffer setting exists) */
bool fw_has_rxring(void)
{
  if (project_version[0] == 0) read_version(USBSID_VERSION, 0);
  const char * v = project_version;
  while (*v != 0 && !isdigit((unsigned char)*v)) v++;
  int ma = 0, mi = 0, pa = 0;
  if (sscanf(v, "%d.%d.%d", &ma, &mi, &pa) != 3) return false;
  if (ma != 0) return ma > 0;
  if (mi != 8) return mi > 8;
  return pa > 1;
}

/* True for firmware v0.9.1 or newer, which has in-band config mode */
bool fw_has_inband(void)
{
  if (project_version[0] == 0) read_version(USBSID_VERSION, 0);
  const char * v = project_version;
  while (*v != 0 && !isdigit((unsigned char)*v)) v++;
  int ma = 0, mi = 0, pa = 0;
  if (sscanf(v, "%d.%d.%d", &ma, &mi, &pa) != 3) return false;
  if (ma != 0) return ma > 0;
  if (mi != 9) return mi > 9;
  return pa >= 1;
}

void read_config(void);

/* SID types, chip types and reported ids of a config, in firmware slot order */
static CfgFmoplSlots fmopl_slots(const Config * config)
{
  const Socket * s1 = &config->socketOne;
  const Socket * s2 = &config->socketTwo;
  const CfgFmoplSlots slots = {
    .id       = { s1->sid1.id, s1->sid2.id, s2->sid1.id, s2->sid2.id },
    .type     = { s1->sid1.type, s1->sid2.type, s2->sid1.type, s2->sid2.type },
    .chiptype = { s1->chiptype, s2->chiptype },
  };
  return slots;
}

/* Print why a slot typed FMOpl cannot hold it or loses it */
static void fmopl_report(const CfgFmoplPick * pick)
{
  for (int i = 0; i < CFG_FMOPL_SLOTS; i++) {
    const int socket = (i / 2) + 1, sid = (i % 2) + 1;
    if (pick->refused & (1 << i))
      printf("Socket %d SID %d: SIDKick-pico runs FMOpl on SID 2 only\n", socket, sid);
    if (pick->unaddressed & (1 << i))
      printf("Socket %d SID %d: typed FMOpl but has no address\n", socket, sid);
    if (pick->cleared & (1 << i))
      printf("Socket %d SID %d: FMOpl gets cleared\n", socket, sid);
  }
}

/* FMOpl pick of a config with SID ids that the firmware assigns to its sockets */
static CfgFmoplPick fmopl_config_pick(const Config * config)
{
  CfgFmoplSlots slots = fmopl_slots(config);
  cfg_fmopl_ids(config->socketOne.enabled, config->socketOne.dualsid,
    config->socketTwo.enabled, config->socketTwo.dualsid,
    (config->flipped && !config->mirrored), config->mixed, slots.id);
  return cfg_fmopl_pick(&slots);
}

/* False when FMOpl is enabled and no SID can hold it, prints why */
static bool fmopl_config_valid(const Config * config)
{
  if (!config->FMOpl.enabled) return true;
  const CfgFmoplPick pick = fmopl_config_pick(config);
  if (pick.sidno != 0) return true;
  fmopl_report(&pick);
  printf("Warning: FMOpl is enabled but no SID can hold it\n");
  return false;
}

/* Send the FMOpl setting that matches a socket config sent by write_config() */
static void write_fmopl_config(const Config * config)
{
  const CfgFmoplPick pick = fmopl_config_pick(config);
  const bool enable = config->FMOpl.enabled;
  uint8_t en = 0, sidno = 0;

  if (!enable) {
    if (pick.sidno != 0 || pick.refused != 0 || pick.unaddressed != 0)
      printf("Warning: FMOpl is not enabled, clearing the SID typed FMOpl\n");
  } else {
    fmopl_report(&pick);
  }
  /* fmopl_config_valid() refuses a config without a command before any send */
  if (cfg_fmopl_command(enable, &pick, &en, &sidno)) {
    write_config_command(SET_CONFIG,BOARD_FMOPL,en,sidno,0);
  }
}

/* Enable FMOpl on the SID typed FMOpl in board config */
static void enable_board_fmopl(void)
{
  memset(read_data_uber, 0, count_of(read_data_uber));
  read_config();
  if (config[0] != READ_CONFIG || config[1] != 0x7F) {
    printf("Board config not read, FMOpl not set\n");
    cfg_fail(CFG_EXIT_FAIL);
    return;
  }
  const CfgFmoplSlots slots = fmopl_slots(&usbsid_config);
  const CfgFmoplPick pick = cfg_fmopl_pick(&slots);
  uint8_t en = 0, sidno = 0;

  fmopl_report(&pick);
  if (!cfg_fmopl_command(true, &pick, &en, &sidno)) {
    printf("Warning: no SID can hold FMOpl, nothing sent. Set a SID type to FMOpl: '-sock N -sid2 4'\n");
    cfg_fail(CFG_EXIT_USAGE);
    return;
  }
  printf("Assigning FMOpl to SID %u\n", sidno);
  write_config_command(SET_CONFIG,BOARD_FMOPL,en,sidno,0);
}

void write_config(Config * config)
{
  /* General */
  write_config_command(SET_CONFIG,0x0,
    clockspeed_n(config->clock_rate),
    (int)config->lock_clockrate,0);

  /* Features, send before sockets: socket enable and dual SID writes
     number SIDs from them */
  write_config_command(SET_CONFIG,0xC,(int)config->mirrored,0,0);
  write_config_command(SET_CONFIG,0xD,(int)config->flipped,0,0);
  write_config_command(SET_CONFIG,0xE,(int)config->mixed,0,0);

  /* socketOne */
  write_config_command(SET_CONFIG,0x1,0x0,config->socketOne.enabled,0);
  write_config_command(SET_CONFIG,0x1,0x1,config->socketOne.dualsid,0);
  write_config_command(SET_CONFIG,0x1,0x2,config->socketOne.chiptype,0);
  /* write_config_command(SET_CONFIG,0x1,0x3,config->socketOne.clonetype,0); */
  write_config_command(SET_CONFIG,0x1,0x4,config->socketOne.sid1.type,0);
  write_config_command(SET_CONFIG,0x1,0x5,config->socketOne.sid2.type,0);

  /* socketTwo */
  write_config_command(SET_CONFIG,0x2,0x0,config->socketTwo.enabled,0);
  write_config_command(SET_CONFIG,0x2,0x1,config->socketTwo.dualsid,0);
  write_config_command(SET_CONFIG,0x2,0x2,config->socketTwo.chiptype,0);
  /* write_config_command(SET_CONFIG,0x2,0x3,config->socketTwo.clonetype,0); */
  write_config_command(SET_CONFIG,0x2,0x4,config->socketTwo.sid1.type,0);
  write_config_command(SET_CONFIG,0x2,0x5,config->socketTwo.sid2.type,0);

  /* LED */
  write_config_command(SET_CONFIG,0x3,0x0,config->LED.enabled,0);
  write_config_command(SET_CONFIG,0x3,0x1,config->LED.idle_breathe,0);

  /* RGBLED */
  write_config_command(SET_CONFIG,0x4,0x0,config->RGBLED.enabled,0);
  write_config_command(SET_CONFIG,0x4,0x1,config->RGBLED.idle_breathe,0);
  write_config_command(SET_CONFIG,0x4,0x2,config->RGBLED.brightness,0);
  write_config_command(SET_CONFIG,0x4,0x3,config->RGBLED.sid_to_use,0);

  /* FMOpl */
  write_fmopl_config(config);

  /* Audio switch (works on PCB v1.3+ only) */
  write_config_command(SET_CONFIG,0xA,config->stereo_en,0,0);
  write_config_command(SET_CONFIG,0xB,config->lock_audio_sw,0,0);

  if (fw_has_rxring()) write_config_command(SET_CONFIG,BOARD_RXRING,(int)config->rx_ring,0,0);  /* USB RX ringbuffer, applies after save and reboot */
  if (fw_has_inband()) write_config_command(SET_CONFIG,BOARD_INBAND,(int)config->inband,0,0);  /* In-band config mode */

  printf("Sending save config command\n");
  save_config(0);

  return;
}

void print_cfg_buffer(const uint8_t *buf, size_t len)
{
  printf("[PRINT CFG BUFFER START (len: %ld)]\n", len);
  for (int i = 0; i < (int)len; ++i) {
    if (i == 0)
      printf("[R%03d] ", i);
    printf("%02x", buf[i]);
    if (i == (len - 1)) {
      printf("\n");
    } else if ((i != 0) && (i % 16 == 15)) {
      printf("\n[R%03d] ", i+1);
    } else {
      printf(" ");
    }
  }
  printf("[PRINT CFG BUFFER END]\n");
  return;
}

void read_sid_clockspeed(void)
{
  memset(config_buffer+1, 0, (count_of(config_buffer))-1);
  config_buffer[1] = 0x57;
  write_chars(config_buffer, count_of(config_buffer));

  int len;
  memset(read_data, 0, count_of(read_data));
  len = read_chars(read_data, count_of(read_data));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data[0]);
  read_clock_rate = clockrates[read_data[0]];
  return;
}

void print_sid_clockspeed(void)
{
  printf("USBSID-Pico SID Clockrate is set to: %u\n", read_clock_rate);
}

void read_version(uint8_t cmd, int print_version)
{
  memset(config_buffer+1, 0, (count_of(config_buffer))-1);
  config_buffer[1] = cmd;
  write_chars(config_buffer, count_of(config_buffer));

  int len;
  memset(read_data_uber, 0, count_of(read_data_uber));
  len = read_chars(read_data_uber, count_of(read_data_uber));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_uber[0]);

  for (int i = 0; i < count_of(version) ; i++) {
    version[i] = read_data_uber[i];
  }
  if (len == (MAX_BUFFER_SIZE * 2) && read_data_uber[0] == cmd) {
    const int code = cfg_exit_code;  /* Trailing packet read may get nothing */
    len = read_chars(read_data_uber, count_of(read_data_uber));
    cfg_exit_code = code;
  }
  if (cmd == USBSID_VERSION) {
    memcpy(&project_version[0], &version[1], count_of(project_version) - 1);
    if (print_version == 1 || debug == 1) printf("v%s\n", project_version);
  }
  if (cmd == US_PCB_VERSION) {
    memcpy(&pcb_version[0], &version[1], count_of(pcb_version) - 1);
    if (print_version == 1 || debug == 1) printf("v%s\n", pcb_version);
  }

  if(debug == 1) print_cfg_buffer(read_data_uber, (MAX_BUFFER_SIZE * 2));
  return;
}

void print_version_int(void)
{ /* Request byte 2 = 1 makes v0.7.2+ reply with one FW_VERSION_INT byte, older firmware sends the 64 byte string reply */
  uint8_t buf[64] = {0};
  write_config_command(USBSID_VERSION, 0x1, 0x0, 0x0, 0x0);
  int len = read_chars(buf, count_of(buf));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, buf[0]);
  if (len < 1) {
    printf("Firmware version int: could not read\n");
    return;
  }
  if (len > 1 && buf[0] == USBSID_VERSION && buf[1] != 0) {
    printf("Firmware version int: not supported (firmware older than v0.7.2)\n");
    return;
  }
  printf("Firmware version int: %u\n", buf[0]);
  return;
}

void set_cfg_from_buffer(const uint8_t * buff, size_t len)
{
  static uint32_t clockrate = 0;
  for (int i = 0; i < (int)len; ++i) {
    if (debug == 1) {
      printf("BUFF[%d] = %02X\n", i, buff[i]);
    }
    switch(i) {
      case 0 ... 1:
        continue;
      case 2:
        usbsid_config.need_confirmation = (bool)buff[i];
        break;
      case 3:
        usbsid_config.socket_change_detect = (bool)buff[i];
        break;
      case 4:
        usbsid_config.preset_auto_detect = (bool)(buff[i] & 0x80);  /* 0bn000000 ~ n == 1 or 0 */
        break;
      case 5:
        usbsid_config.lock_clockrate = buff[i];
        break;
      case 6:
        usbsid_config.external_clock = (buff[i] & 0b1);
        usbsid_config.board_clock_link = ((buff[i] >> 1) & 0b1);
        break;
      case 59:
        usbsid_config.rx_ring = (buff[i] & 0b1);
        break;
      case 48:
        usbsid_config.inband = (buff[i] & 0b1);
        break;
      case 7:
        clockrate |= (buff[i] << 16);
        clockrate |= (buff[i+1] << 8);
        clockrate |= buff[i+2];
        usbsid_config.clock_rate = clockrate;
        break;
      case 10:
        usbsid_config.socketOne.enabled = buff[i];
        break;
      case 11:
        usbsid_config.socketOne.dualsid = buff[i];
        break;
      case 12:
        usbsid_config.socketOne.chiptype = buff[i];
        break;
      case 13:
        usbsid_config.socketOne.sid1.id = (buff[i] & 0xF);
        usbsid_config.socketOne.sid2.id = ((buff[i] & 0xF0) >> 4);
        usbsid_config.socketOne.sid1.id   = ((usbsid_config.socketOne.sid1.id < 4) ? usbsid_config.socketOne.sid1.id : 0xFF);
        usbsid_config.socketOne.sid2.id   = ((usbsid_config.socketOne.sid2.id < 4) ? usbsid_config.socketOne.sid2.id : 0xFF);
        usbsid_config.socketOne.sid1.addr = ((usbsid_config.socketOne.sid1.id < 4) ? sid_addresses[usbsid_config.socketOne.sid1.id] : 0xFF);
        usbsid_config.socketOne.sid2.addr = ((usbsid_config.socketOne.sid2.id < 4) ? sid_addresses[usbsid_config.socketOne.sid2.id] : 0xFF);
        break;
      case 14:
        usbsid_config.socketOne.sid1.type = buff[i];
        break;
      case 15:
        usbsid_config.socketOne.sid2.type = buff[i];
        break;
      case 20:
        usbsid_config.socketTwo.enabled = buff[i];
        break;
      case 21:
        usbsid_config.socketTwo.dualsid = buff[i];
        break;
      case 23:
        usbsid_config.socketTwo.chiptype = buff[i];
        break;
      case 24:
        usbsid_config.socketTwo.sid1.id = (buff[i] & 0xF);
        usbsid_config.socketTwo.sid2.id = ((buff[i] & 0xF0) >> 4);
        usbsid_config.socketTwo.sid1.id   = ((usbsid_config.socketTwo.sid1.id < 4) ? usbsid_config.socketTwo.sid1.id : 0xFF);
        usbsid_config.socketTwo.sid2.id   = ((usbsid_config.socketTwo.sid2.id < 4) ? usbsid_config.socketTwo.sid2.id : 0xFF);
        usbsid_config.socketTwo.sid1.addr = ((usbsid_config.socketTwo.sid1.id < 4) ? sid_addresses[usbsid_config.socketTwo.sid1.id] : 0xFF);
        usbsid_config.socketTwo.sid2.addr = ((usbsid_config.socketTwo.sid2.id < 4) ? sid_addresses[usbsid_config.socketTwo.sid2.id] : 0xFF);
        break;
      case 25:
        usbsid_config.socketTwo.sid1.type = buff[i];
        break;
      case 26:
        usbsid_config.socketTwo.sid2.type = buff[i];
        break;
      case 30:
        usbsid_config.LED.enabled = buff[i];
        break;
      case 31:
        usbsid_config.LED.idle_breathe = buff[i];
        break;
      case 40:
        usbsid_config.RGBLED.enabled = buff[i];
        break;
      case 41:
        usbsid_config.RGBLED.idle_breathe = buff[i];
        break;
      case 42:
        usbsid_config.RGBLED.brightness = buff[i];
        break;
      case 43:
        usbsid_config.RGBLED.sid_to_use = buff[i];
        break;
      case CFG_IDX_MIDI_UART:
        usbsid_config.Midi.uart_in = ((buff[i] >> 7) & 0b1);
        usbsid_config.Midi.uart_pin = (buff[i] & 0x7F);
        break;
      case 51:
        usbsid_config.Cdc.enabled = buff[i];
        break;
      case 52:
        usbsid_config.WebUSB.enabled = buff[i];
        break;
      case 53:
        usbsid_config.Asid.enabled = buff[i];
        break;
      case 54:
        usbsid_config.Midi.enabled = buff[i];
        break;
      case 55:
        usbsid_config.FMOpl.enabled = buff[i];
        break;
      case 56:
        usbsid_config.FMOpl.sidno = buff[i];
        break;
      case 57:
        usbsid_config.stereo_en = buff[i];
        break;
      case 58:
        usbsid_config.lock_audio_sw = buff[i];
        break;
      case 60:
        usbsid_config.mirrored = (buff[i] & 0b1);
        usbsid_config.flipped  = ((buff[i] & 0b10) >> 1);
        usbsid_config.mixed    = ((buff[i] & 0b100) >> 2);
        break;
      default:
        break;
    }
  }
  return;
}

void set_socketcfg_from_buffer(const uint8_t * buff, size_t len)
{
  if (buff[0] != READ_SOCKETCFG
    || buff[1] != 0x7F
    || buff[len - 1] != 0xFF
    || len != SOCKET_BUFFER_SIZE) {
    printf("Socket config buffer with length %ld verification failed %02X %02X %02X,\ndisplayed information can be incorrect!\n",
      len, buff[0], buff[1], buff[len - 1]);
    cfg_fail(CFG_EXIT_FAIL);
    return;
  }

  usbsid_config.socketOne.enabled   = (socket_config[2] >> 4) & 0xF;
  usbsid_config.socketOne.dualsid   = (socket_config[2] & 0xF);
  usbsid_config.socketOne.chiptype  = (socket_config[3] & 0xF);
  usbsid_config.socketOne.sid1.id   = (socket_config[8] & 0xF);
  usbsid_config.socketOne.sid2.id   = ((socket_config[8] >> 4) & 0xF);
  usbsid_config.socketOne.sid1.type = (socket_config[4] >> 4) & 0xF;
  usbsid_config.socketOne.sid2.type = (socket_config[4] & 0xF);

  usbsid_config.socketOne.sid1.id   = ((usbsid_config.socketOne.sid1.id < 4) ? usbsid_config.socketOne.sid1.id : 0xFF);
  usbsid_config.socketOne.sid2.id   = ((usbsid_config.socketOne.sid2.id < 4) ? usbsid_config.socketOne.sid2.id : 0xFF);
  usbsid_config.socketOne.sid1.addr = ((usbsid_config.socketOne.sid1.id < 4) ? sid_addresses[usbsid_config.socketOne.sid1.id] : 0xFF);
  usbsid_config.socketOne.sid2.addr = ((usbsid_config.socketOne.sid2.id < 4) ? sid_addresses[usbsid_config.socketOne.sid2.id] : 0xFF);

  usbsid_config.socketTwo.enabled   = (socket_config[5] >> 4) & 0xF;
  usbsid_config.socketTwo.dualsid   = (socket_config[5] & 0xF);
  usbsid_config.socketTwo.chiptype  = (socket_config[6] & 0xF);
  usbsid_config.socketTwo.sid1.id   = (socket_config[9] & 0xF);
  usbsid_config.socketTwo.sid2.id   = ((socket_config[9] >> 4) & 0xF);
  usbsid_config.socketTwo.sid1.type = (socket_config[7] >> 4) & 0xF;
  usbsid_config.socketTwo.sid2.type = (socket_config[7] & 0xF);

  usbsid_config.socketTwo.sid1.id   = ((usbsid_config.socketTwo.sid1.id < 4) ? usbsid_config.socketTwo.sid1.id : 0xFF);
  usbsid_config.socketTwo.sid2.id   = ((usbsid_config.socketTwo.sid2.id < 4) ? usbsid_config.socketTwo.sid2.id : 0xFF);
  usbsid_config.socketTwo.sid1.addr = ((usbsid_config.socketTwo.sid1.id < 4) ? sid_addresses[usbsid_config.socketTwo.sid1.id] : 0xFF);
  usbsid_config.socketTwo.sid2.addr = ((usbsid_config.socketTwo.sid2.id < 4) ? sid_addresses[usbsid_config.socketTwo.sid2.id] : 0xFF);

  usbsid_config.mirrored            = (socket_config[10] & 0b1);
  usbsid_config.flipped             = ((socket_config[10] & 0b10) >> 1);
  usbsid_config.mixed               = ((socket_config[10] & 0b100) >> 2);

  return;
}

void write_net_string_command(uint8_t subcmd, const char * str)
{
  uint8_t len = (str == NULL) ? 0 : (uint8_t)strlen(str);
  uint8_t buf[MAX_BUFFER_SIZE] = { (uint8_t)((COMMAND << 6) | CONFIG), subcmd, len };
  if (len != 0) memcpy(&buf[3], str, len);
  write_chars(buf, 3 + len);
  return;
}

void set_netcfg_from_buffer(const uint8_t * buff, size_t len)
{
  /* buff holds MAX_BUFFER_SIZE bytes, len is the actual reply length */
  if (len < MAX_BUFFER_SIZE
    || buff[0] != READ_NETCFG
    || buff[1] != 0x7F
    || buff[MAX_BUFFER_SIZE - 1] != 0xFF) {
    printf("Net config buffer with length %ld verification failed %02X %02X %02X,\ndisplayed information can be incorrect!\n",
      len, buff[0], buff[1], buff[MAX_BUFFER_SIZE - 1]);
    cfg_fail(CFG_EXIT_FAIL);
    return;
  }

  memset(net_cfg.ssid, 0, sizeof(net_cfg.ssid));
  memcpy(net_cfg.ssid, &buff[2], sizeof(net_cfg.ssid) - 1);
  memset(net_cfg.hostname, 0, sizeof(net_cfg.hostname));
  memcpy(net_cfg.hostname, &buff[35], sizeof(net_cfg.hostname) - 1);
  /* Read direction is little endian, unlike NSD_SET_PORT's write direction */
  net_cfg.nsd_port = (uint16_t)(buff[59] | (buff[60] << 8));
  net_cfg.flags.wifi_enabled      = (buff[61] & 0b1);
  net_cfg.flags.nsd_enabled       = ((buff[61] & 0b10) >> 1);
  net_cfg.flags.bt_nsd_enabled    = ((buff[61] & 0b100) >> 2);
  net_cfg.flags.discovery_enabled = ((buff[61] & 0b1000) >> 3);
  net_cfg.usbnet_ip_mode          = ((buff[61] & 0b110000) >> 4);
  net_cfg.usbnet_enabled          = ((buff[61] & 0b1000000) >> 6);

  return;
}

void read_net_config(void)
{
  memset(net_config, 0, count_of(net_config));
  config_buffer[1] = READ_NETCFG;
  write_chars(config_buffer, count_of(config_buffer));

  int len;
  memset(read_data_uber, 0, count_of(read_data_uber));
  len = read_chars(read_data_uber, count_of(read_data_uber));  /* Consumes trailing CDC ZLP */
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_uber[0]);
  if (len < 0) len = 0;
  memcpy(net_config, read_data_uber, (len < MAX_BUFFER_SIZE ? len : MAX_BUFFER_SIZE));

  if (debug == 1) print_cfg_buffer(net_config, count_of(net_config));

  set_netcfg_from_buffer(net_config, (size_t)len);
  return;
}

static bool read_wifi_ip(uint8_t * out)
{ /* Read WIFI_READ_IP reply into out[5], false on bad reply */
  write_config_command(WIFI_READ_IP, 0x0, 0x0, 0x0, 0x0);

  int len;
  memset(out, 0, 5);
  len = read_chars(out, 5);
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, out[0]);
  if (len != 5) cfg_fail(CFG_EXIT_FAIL);
  return (len == 5);
}

static void print_wifi_ip_line(const uint8_t * ip)
{
  if (ip[0] == 3) printf("IP address:   %u.%u.%u.%u\n", ip[1], ip[2], ip[3], ip[4]);
  else printf("IP address:   -\n");
  return;
}

static bool require_usbnet_support(const char * opt)
{ /* USB network (NCM) builds report feature bit 1 */
  if (!require_net_support()) return false;
  if (!board_has_usbnet()) {
    printf("This USBSID-Pico was not built with USB network (NCM) support, %s unavailable!\n", opt);
    cfg_fail(CFG_EXIT_USAGE);
    return false;
  }
  return true;
}

static bool read_usbnet_ipcfg(uint8_t * out)
{ /* Read USBNET_READ_IPCFG reply into out[13], false on bad reply */
  write_config_command(USBNET_READ_IPCFG, 0x0, 0x0, 0x0, 0x0);

  int len;
  memset(out, 0, 13);
  len = read_chars(out, 13);
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, out[0]);
  if (len != 13) cfg_fail(CFG_EXIT_FAIL);
  return (len == 13);
}

static void print_usbnet_ipcfg(void)
{
  uint8_t ipcfg[13];
  if (!read_usbnet_ipcfg(ipcfg)) {
    printf("Could not read USB network IP config, update firmware\n");
    return;
  }
  printf("USB network IP config:\n");
  printf("  IP mode:       %s%s\n", (ipcfg[0] < 3 ? usbnet_ip_modes[ipcfg[0]] : "invalid"), (ipcfg[0] == 2 ? " (default)" : ""));
  printf("  Static IP:     %u.%u.%u.%u\n", ipcfg[1], ipcfg[2], ipcfg[3], ipcfg[4]);
  printf("  Netmask:       %u.%u.%u.%u\n", ipcfg[5], ipcfg[6], ipcfg[7], ipcfg[8]);
  printf("  Gateway:       %u.%u.%u.%u\n", ipcfg[9], ipcfg[10], ipcfg[11], ipcfg[12]);
  return;
}

static bool parse_usbnet_static(const char * arg, uint8_t * out)
{ /* "ip,netmask[,gateway]" dotted quads into out[12], gateway defaults to 0.0.0.0 */
  char tmp[64];
  if (strlen(arg) >= sizeof(tmp)) return false;
  strcpy(tmp, arg);
  memset(out, 0, 12);
  char * save = NULL;
  int fields = 0;
  for (char * tok = strtok_r(tmp, ",", &save); tok != NULL; tok = strtok_r(NULL, ",", &save)) {
    if (fields >= 3) return false;
    unsigned a, b, c, d;
    int n = 0;
    if (sscanf(tok, "%u.%u.%u.%u%n", &a, &b, &c, &d, &n) != 4 || tok[n] != '\0') return false;
    if (a > 255 || b > 255 || c > 255 || d > 255) return false;
    out[fields * 4 + 0] = (uint8_t)a;
    out[fields * 4 + 1] = (uint8_t)b;
    out[fields * 4 + 2] = (uint8_t)c;
    out[fields * 4 + 3] = (uint8_t)d;
    fields++;
  }
  return (fields >= 2);
}

void print_wifi_status(void)
{
  write_config_command(WIFI_STATUS, 0x0, 0x0, 0x0, 0x0);

  int len;
  memset(wifi_status, 0, count_of(wifi_status));
  len = read_chars(wifi_status, count_of(wifi_status));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X byte 1 = %02X byte 2 = %02X byte 3 = %02X\n", len, wifi_status[0], wifi_status[1], wifi_status[2], wifi_status[3]);

  if (len != 4) {
    printf("Could not read WiFi status, got %d bytes instead of 4\n", len);
    cfg_fail(CFG_EXIT_FAIL);
    return;
  }

  const char * link = (wifi_status[0] == 0xFF ? "N/A (not a WiFi/net build)"
    : (wifi_status[0] <= 1 ? onoff[wifi_status[0]] : "invalid reply"));
  const char * nsd = (wifi_status[1] == 0xFF ? "N/A (NSD not enabled)"
    : (wifi_status[1] <= 1 ? onoff[wifi_status[1]] : "invalid reply"));
  printf("WiFi link:    %s\n", link);
  printf("NSD session:  %s\n", nsd);
  if (wifi_status[2] == 1) {
    printf("RSSI:         %d dBm\n", (int)(int8_t)wifi_status[3]);
  } else if (wifi_status[2] == 0xFF) {
    printf("RSSI:         N/A (not a WiFi/net build)\n");
  } else {
    printf("RSSI:         N/A\n");
  }

  if (!read_us_features()) {
    printf("WiFi state:   unknown (could not read feature byte)\n");
  } else if (board_has_net() || board_has_nsd()) {
    uint8_t ip[5];
    if (!read_wifi_ip(ip)) {
      printf("Could not read WiFi state\n");
      return;
    }
    printf("WiFi state:   %s\n", (ip[0] == 0xFF ? "n/a" : (ip[0] <= 3 ? wifi_states[ip[0]] : "invalid reply")));
    print_wifi_ip_line(ip);
  }
  return;
}

void print_net_config(void)
{
  printf("Network config summary:\n");
  printf("  SSID:          %s\n", net_cfg.ssid);
  printf("  Hostname:      %s\n", net_cfg.hostname);
  printf("  NSD port:      %u\n", net_cfg.nsd_port);
  printf("  WiFi:          %s\n", enabled[(int)net_cfg.flags.wifi_enabled]);
  printf("  NSD:           %s\n", enabled[(int)net_cfg.flags.nsd_enabled]);
  printf("  Bluetooth NSD: %s\n", enabled[(int)net_cfg.flags.bt_nsd_enabled]);
  printf("  Discovery:     %s\n", enabled[(int)net_cfg.flags.discovery_enabled]);
  if (!read_us_features()) {
    printf("  IP address:    unknown (could not read feature byte)\n");
  } else if (board_has_net() || board_has_nsd()) {
    if (board_has_usbnet()) printf("  USB network:   %s\n", enabled[(int)net_cfg.usbnet_enabled]);
    if (board_has_usbnet()) printf("  IP mode:       %s%s\n", (net_cfg.usbnet_ip_mode < 3 ? usbnet_ip_modes[net_cfg.usbnet_ip_mode] : "invalid"), (net_cfg.usbnet_ip_mode == 2 ? " (default)" : ""));
    uint8_t ip[5];
    if (!read_wifi_ip(ip)) printf("  IP address:    could not read\n");
    else if (ip[0] == 3) printf("  IP address:    %u.%u.%u.%u\n", ip[1], ip[2], ip[3], ip[4]);
    else printf("  IP address:    -\n");
  }
  return;
}

bool read_us_features(void)
{ /* Read and cache US_FEATURES, false when the reply is invalid */
  if (us_features_read) return true;

  write_config_command(US_FEATURES, 0x0, 0x0, 0x0, 0x0);
  uint8_t buf[1] = {0};
  int len = read_chars(buf, count_of(buf));
  if (debug == 1) printf("Read %d byte of data, byte 0 = %02X\n", len, buf[0]);
  if (len != 1) {
    printf("Could not read feature byte, got %d bytes instead of 1\n", len);
    cfg_fail(CFG_EXIT_FAIL);
    return false;
  }
  us_features = buf[0];
  us_features_read = true;
  return true;
}

static bool board_feature(uint8_t mask)
{
  return (read_us_features() && (us_features & mask) != 0);
}

bool board_is_rp2350(void)
{
  return board_feature(0b00000001);
}

bool board_has_usbnet(void)
{
  return board_feature(0b00000010);
}

bool board_has_rgbvu(void)
{
  return board_feature(0b00000100);
}

bool board_has_pio_uart(void)
{
  return board_feature(0b00001000);
}

bool board_has_net(void)
{
  return board_feature(0b00010000);
}

bool board_has_nsd(void)
{
  return board_feature(0b00100000);
}

bool board_has_sidstream(void)
{
  return board_feature(0b01000000);
}

bool board_has_emulator(void)
{
  return board_feature(0b10000000);
}

bool require_net_support(void)
{
  if (!read_us_features()) {
    printf("Could not query board features, network command aborted!\n");
    return false;
  }
  if (!board_has_net() && !board_has_nsd()) {
    printf("This USBSID-Pico was not built with network support, network command unavailable!\n");
    cfg_fail(CFG_EXIT_USAGE);
    return false;
  }
  return true;
}

bool require_wifi_support(void)
{
  if (!read_us_features()) {
    printf("Could not query board features, network command aborted!\n");
    return false;
  }
  if (!board_has_net()) {
    printf("This USBSID-Pico was not built with WiFi/Bluetooth support, network command unavailable!\n");
    cfg_fail(CFG_EXIT_USAGE);
    return false;
  }
  return true;
}

bool require_emulator_support(void)
{ /* SET/START/STOP/RESTART_C64_MIDIAPP are no-ops on firmware without ONBOARD_EMULATOR */
  if (!read_us_features()) {
    printf("Could not query board features, C64 MIDI app command aborted!\n");
    return false;
  }
  if (!board_has_emulator()) {
    printf("This USBSID-Pico was not built with the embedded emulator, C64 MIDI app command unavailable!\n");
    cfg_fail(CFG_EXIT_USAGE);
    return false;
  }
  return true;
}

bool require_nsd_support(void)
{
  if (!require_net_support()) return false;
  if (!board_has_nsd()) {
    printf("This USBSID-Pico was not built with Network SID Device support, NSD command unavailable!\n");
    cfg_fail(CFG_EXIT_USAGE);
    return false;
  }
  return true;
}

void print_config(void)
{
  printf("Config Overview:\n");
  if (pcb_version[0] != 0) printf("  PCB version = v%s\n", pcb_version);
  if (project_version[0] != 0) printf("  Firmware version = v%s\n", project_version);
  const int code = cfg_exit_code;
  const bool have_features = read_us_features();
  cfg_exit_code = code;  /* Optional query, older firmware has none */
  if (!have_features) {
    printf("  Firmware features: unknown (could not read feature byte)\n");
  } else {
    printf("  Firmware for %s compiled with:\n",
    (board_is_rp2350() ? "rp2350" : "rp2040"));
    if(!board_has_net()) {
      printf("    - LED Vu meter\n");
      if (board_has_rgbvu()) {
        printf("    - RGB LED Vu meter\n");
      }
    } else {
      printf("    - LED Status indicator\n");
    }
    if (board_has_pio_uart()) printf("    - PIO UART\n");
    if (board_has_net())      printf("    - WiFi & Bluetooth\n");
    if (board_has_usbnet())   printf("    - USB network\n");
    if (board_has_nsd())      printf("      - with Network SID Device\n");
    if (board_has_sidstream()) printf("    - SID register stream\n");
    if (board_has_emulator()) printf("    - Embedded USBSID-Player\n");
    if (board_has_emulator()) printf("      - with Cynthcart (© Paul Slocum)\n");
    if (board_has_emulator()) printf("      - with SID SYNTH (© LukHash)\n");
  }
  printf("\n");
  printf("  Clock settings:\n");
  printf("    %s C64 clockrate = %d\n",
    intext[(int)usbsid_config.external_clock], (int)usbsid_config.clock_rate);
  printf("    Board clock link (GPIO 17) = %s\n",
    enabled[(int)usbsid_config.board_clock_link]);
  printf("    Clock rate = %s\n",
    locked[(int)usbsid_config.lock_clockrate]);
  printf("\n");
  printf("  Socket One %s\n",
    enabled[(int)usbsid_config.socketOne.enabled]);
  if (usbsid_config.socketOne.enabled) {
    printf("      set as %s\n",
      us_socket[(int)usbsid_config.socketOne.dualsid]);
    printf("      Chip is %s\n",
      chiptypes[(int)usbsid_config.socketOne.chiptype]);
    printf("      %s as SID1 @ addr $%02x with id %d\n",
      sidtypes[(int)usbsid_config.socketOne.sid1.type],
      usbsid_config.socketOne.sid1.addr,
      usbsid_config.socketOne.sid1.id);
  if (usbsid_config.socketOne.dualsid)
    printf("      %s as SID2 @ addr $%02x with id %d\n",
      sidtypes[(int)usbsid_config.socketOne.sid2.type],
      usbsid_config.socketOne.sid2.addr,
      usbsid_config.socketOne.sid2.id);
  }
  printf("  Socket Two %s\n",
    enabled[(int)usbsid_config.socketTwo.enabled]);
  if (usbsid_config.socketTwo.enabled) {
    printf("      set as %s\n",
      us_socket[(int)usbsid_config.socketTwo.dualsid]);
    printf("      Chip is %s\n",
      chiptypes[(int)usbsid_config.socketTwo.chiptype]);
    printf("      %s as SID1 @ addr $%02x with id %d\n",
      sidtypes[(int)usbsid_config.socketTwo.sid1.type],
      usbsid_config.socketTwo.sid1.addr,
      usbsid_config.socketTwo.sid1.id);
  if (usbsid_config.socketTwo.dualsid)
    printf("      %s as SID2 @ addr $%02x with id %d\n",
      sidtypes[(int)usbsid_config.socketTwo.sid2.type],
      usbsid_config.socketTwo.sid2.addr,
      usbsid_config.socketTwo.sid2.id);
  }
  printf("\n");
  printf("  Preset silent auto detection = %s\n", enabled[usbsid_config.preset_auto_detect]);
  printf("  Mirror Socket Two to Socket One = %s\n", enabled[usbsid_config.mirrored]);
  printf("  Flip Socket One and Socket One  = %s\n", enabled[usbsid_config.flipped]);
  printf("  Mix socket addresses (Quad SID) = %s\n", enabled[usbsid_config.mixed]);
  printf("\n");
  printf("  FMOpl is %s\n",
    enabled[(int)usbsid_config.FMOpl.enabled]);
  if (usbsid_config.FMOpl.enabled)
    printf("  FMOpl available @ SID %d\n",
      (int)usbsid_config.FMOpl.sidno);
  printf("\n");
  printf("  Audio switch is set to %s\n",
    mono_stereo[(int)usbsid_config.stereo_en]);
  printf("  Audio switch position = %s\n",
    locked[(int)usbsid_config.lock_audio_sw]);
  printf("\n");
  printf("  Pico LED is %s, Breathing effect when idle? %s\n",
    enabled[(int)usbsid_config.LED.enabled],
    truefalse[(int)usbsid_config.LED.idle_breathe]);
  printf("  Pico RGB LED is %s, Breathing effect when idle? %s\n",
    enabled[(int)usbsid_config.RGBLED.enabled],
    truefalse[(int)usbsid_config.RGBLED.idle_breathe]);
  printf("  RGB LED uses SID %d\n",
    (int)usbsid_config.RGBLED.sid_to_use);
  printf("  RGB LED brightness = %d\n",
    (int)usbsid_config.RGBLED.brightness);
  printf("\n");
  printf("  CDC feature = %s\n",
    enabled[(int)usbsid_config.Cdc.enabled]);
  printf("  WebUSB feature = %s\n",
    enabled[(int)usbsid_config.WebUSB.enabled]);
  printf("  Midi feature =  %s\n",
    enabled[(int)usbsid_config.Midi.enabled]);
  if (usbsid_config.Midi.uart_pin)
    printf("  Midi UART in = %s on GPIO %u\n",
      enabled[(int)usbsid_config.Midi.uart_in], (unsigned)usbsid_config.Midi.uart_pin);
  else printf("  Midi UART in not supported\n");
  printf("  ASID feature = %s\n",
    enabled[(int)usbsid_config.Asid.enabled]);
  if (fw_has_rxring()) printf("  USB RX ringbuffer = %s\n", enabled[(int)usbsid_config.rx_ring]);
  else printf("  USB RX ringbuffer = not supported by firmware\n");
  if (fw_has_inband()) printf("  In-band config mode = %s\n", enabled[(int)usbsid_config.inband]);
  else printf("  In-band config mode = not supported by firmware\n");
  if (have_features && board_has_usbnet()) {
    read_net_config(); /* Switch lives in network config, not in main config */
    const bool net_read = (net_config[0] == READ_NETCFG && net_config[1] == 0x7F);
    printf("  USB network = %s\n", (net_read ? enabled[(int)net_cfg.usbnet_enabled] : "unknown"));
  }
  printf("\n");
  printf("Verification of socket change detection on boot = %s\n",
    enabled[(int)usbsid_config.socket_change_detect]);

  if (usbsid_config.need_confirmation) {
    printf("\n!! CURRENT CONFIGURATION NEEDS TO BE VERIFIED AND ACKNOWLEDGED !!\n\n");
  }
  return;
}

void print_socket_config(void)
{
  printf("Socket config summary:\n");
  printf("  S1: en=%d dual=%d chip=%d\n",
    usbsid_config.socketOne.enabled, usbsid_config.socketOne.dualsid, usbsid_config.socketOne.chiptype);
  printf("      SID1: id=%d addr=0x%02x type=%d\n",
    usbsid_config.socketOne.sid1.id, usbsid_config.socketOne.sid1.addr, usbsid_config.socketOne.sid1.type);
  printf("      SID2: id=%d addr=0x%02x type=%d\n",
    usbsid_config.socketOne.sid2.id, usbsid_config.socketOne.sid2.addr, usbsid_config.socketOne.sid2.type);
  printf("  S2: en=%d dual=%d chip=%d\n",
    usbsid_config.socketTwo.enabled, usbsid_config.socketTwo.dualsid, usbsid_config.socketTwo.chiptype);
  printf("      SID1: id=%d addr=0x%02x type=%d\n",
    usbsid_config.socketTwo.sid1.id, usbsid_config.socketTwo.sid1.addr, usbsid_config.socketTwo.sid1.type);
  printf("      SID2: id=%d addr=0x%02x type=%d\n",
    usbsid_config.socketTwo.sid2.id, usbsid_config.socketTwo.sid2.addr, usbsid_config.socketTwo.sid2.type);
  printf("  Mirrored: %d, Flipped: %d, Mixed: %d\n",
    usbsid_config.mirrored, usbsid_config.flipped, usbsid_config.mixed);
  return;
}

void sid_autodetect(uint8_t detection_routine, uint8_t address)
{
  config_buffer[1] = DETECT_SIDS;
  config_buffer[2] = ((detection_routine == 255) ? 0 : 1);
  config_buffer[3] = detection_routine;
  config_buffer[4] = address;
  write_chars(config_buffer, count_of(config_buffer));
  if (config_buffer[2] == 1) return;

  int len;
  len = read_chars(read_data_uber, count_of(read_data_uber));
  //if (len == 0) len = read_chars(read_data_uber, count_of(read_data_uber));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_uber[0]);
  memcpy(&config[0], &read_data_uber[0], count_of(read_data_uber));

  if (debug == 1) print_cfg_buffer(config, count_of(config));
  set_cfg_from_buffer(config, count_of(config));
  return;
}

void clone_autodetect(void)
{
  config_buffer[1] = DETECT_CLONES;
  write_chars(config_buffer, count_of(config_buffer));

  int len;
  len = read_chars(read_data_uber, count_of(read_data_uber));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_uber[0]);
  memcpy(&config[0], &read_data_uber[0], count_of(read_data_uber));

  if (debug == 1) print_cfg_buffer(config, count_of(config));
  set_cfg_from_buffer(config, count_of(config));
  return;
}

void run_autodetection(bool reboot)
{
  config_buffer[1] = AUTO_DETECT;
  if (reboot) config_buffer[2] = 0x1;
  write_chars(config_buffer, count_of(config_buffer));
  if (reboot) return;

  int len;
  len = read_chars(read_data_uber, count_of(read_data_uber));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_uber[0]);
  memcpy(&config[0], &read_data_uber[0], count_of(read_data_uber));

  if (debug == 1) print_cfg_buffer(config, count_of(config));
  set_cfg_from_buffer(config, count_of(config));
  return;
}

void read_config(void)
{ /* NOTICE: When the config grows outside of 64 bytes, this requires an update */
  memset(config, 0, count_of(config));
  config_buffer[1] = 0x30;
  write_chars(config_buffer, count_of(config_buffer));

  int len;
  len = read_chars(read_data_uber, count_of(read_data_uber));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_uber[0]);
  memcpy(&config, &read_data_uber, count_of(read_data_uber));
  if (len == (MAX_BUFFER_SIZE * 2)) {
    const int code = cfg_exit_code;  /* Trailing packet read may get nothing */
    len = read_chars(read_data_uber, count_of(read_data_uber));
    cfg_exit_code = code;
  }

  if (debug == 1) print_cfg_buffer(config, count_of(config));
  set_cfg_from_buffer(config, count_of(config));
  return;
}

void read_socket_config(void)
{
  memset(socket_config, 0, count_of(socket_config));
  config_buffer[1] = 0x37;
  write_chars(config_buffer, count_of(config_buffer));

  int len;
  len = read_chars(read_data_max, count_of(read_data_max));
  if (debug == 1) printf("Read %d bytes of data, byte 0 = %02X\n", len, read_data_max[0]);
  memcpy(&socket_config, &read_data_max, count_of(socket_config));

  if (debug == 1) {
    printf("Received data raw:\n");
    print_cfg_buffer(read_data_max, count_of(read_data_max));
    printf("Socket config raw:\n");
    print_cfg_buffer(socket_config, count_of(socket_config));
  }

  if ((socket_config[0] == 0x37) &&
      (socket_config[1] == 0x7f) &&
      (socket_config[count_of(socket_config) - 1] == 0xff)) {
    printf("Successfully read socket config\n");
  } else {
    printf("Error reading socket config!\n");
    cfg_fail(CFG_EXIT_FAIL);
    return;
  }

  set_socketcfg_from_buffer(socket_config, count_of(socket_config));
  return;
}

/**
 * @brief Returns default Socket configuration
 *
 * @param int id, the socket id 1 or 2
 */
Socket default_socket(int id)
{
  const SIDChip s1s1 = {
    .id = 0,
    .addr = 0x00,
    .type = 0,
  };
  const SIDChip s2s1 = {
    .id = 1,
    .addr = 0x20,
    .type = 0,
  };
  const SIDChip sNs2 = {
    .id = 0xff,
    .addr = 0xff,
    .type = 1,
  };
  Socket socket_conf = {
    .enabled = true,
    .dualsid = false,
    .chiptype = 0,
    .sid1 = (id == 1 ? s1s1 : s2s1),
    .sid2 = sNs2,
  };
  return socket_conf;
}

void apply_default_socket_settings(void)
{
  /* Socket One */
  usbsid_config.socketOne = default_socket(1);
  /* Socket Two */
  usbsid_config.socketTwo = default_socket(2);
  /* General */
  usbsid_config.mirrored  = false;
  usbsid_config.flipped   = false;
  usbsid_config.mixed     = false;
}


/* -----SIDKICK-pico----- */

void skpico_config_mode(int debug)
{
  if (debug == 1) { printf("SKPico enter config mode\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &init_configmode, 3); /* 0x1f, 0xff */
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Start or extend config mode */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_extend_config_mode(int debug)
{
  if (debug == 1) { printf("SKPico extend config mode\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &config_extend, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Exit config mode */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_exit_reset_config_mode(int debug)
{
  if (debug == 1) { printf("SKPico exit config mode and reset\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &config_exit, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Exit config mode */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_exit_config_mode(int debug)
{
  if (debug == 1) { printf("SKPico exit config mode\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &config_exit, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Exit config mode */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_leave_config_mode(int debug)
{
  if (debug == 1) { printf("SKPico leave config mode\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &config_leave, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Exit config mode */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_update_config(int debug)
{
  if (debug == 1) { printf("SKPico update config\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &config_update, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Update config, doesn't save */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_save_config(int debug)
{
  if (debug == 1) { printf("SKPico update and save config\n"); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &config_writeupdate, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Update & save config */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_select_profile(int profile, int debug)
{
  if (debug == 1) { printf("SKPico select profile %d\n", profile); }
  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &select_profile, 3);
  skpicobuff[1] = (skpicobuff[1] + base_address);
  skpicobuff[2] = profile;
  nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
  write_chars(skpicobuff, 3);  /* Start or extend config mode */
  if (debug == 1) {
    printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
  }
}

void skpico_print_cfgsettings(void)
{
  printf("[PRINT CFG SETTINGS START]\n");
  for (size_t i = 0; i < SKPICO_CONF_SIZE; i++) {
    if (i >= 4 && i <= 7) continue;
    if (i >= 13 && i <= 56) continue;
    if (i == 62 || i == 63) continue;
    if (i == 0 || i == 8) {
      printf("[%02ld] %s: %02X ~ %s\n", i, config_names[i], skpico_config[i], (skpico_config[i] < s_sid_types) ? (char*)sid_types[skpico_config[i]] : (char*)error_type[0]);
      continue;
    }
    if (i == 10 && !is_u64fw) {
      printf("[%02ld] %s: %02X ~ %s\n", i, config_names[i], skpico_config[i], (skpico_config[i] < s_sid2_address) ? (char*)sid2_address[skpico_config[i]] : (char*)error_type[0]);
      continue;
    }
    if ((i == 10 || i == 11) && is_u64fw) {
      printf("[%02ld] %s: %02X ~ Ultimate64\n", i, u64_names[i-10], skpico_config[i]);
      continue;
    }
    if (i == 59) {
      printf("[%02ld] %s: %02X ~ %s\n", i, config_names[i], skpico_config[i], (skpico_config[i] < s_clock_speed) ? (char*)clock_speed[skpico_config[i]] : (char*)error_type[0]);
      continue;
    }
    printf("[%02ld] %s: %02X\n", i, config_names[i], skpico_config[i]);
  }
  printf("[PRINT CFG SETTINGS END]\n");

  return;
}

void skpico_read_config(int profile, int debug, bool init)
{
  memset(skpico_config,0xff,count_of(skpico_config));
  if (debug == 1) {
    print_cfg_buffer(skpico_config, count_of(skpico_config));
  }

  skpico_config_mode(debug);
  if (skpico_v >= 22) {
    skpico_select_profile(profile,debug);
  } else {
    skpico_select_profile(0,debug);
  }

  uint8_t skpicobuff[3] = {0};
  memcpy(skpicobuff, &read_buffer, 3);

  for (int i = 0; i < SKPICO_CONF_SIZE; i++) {
    skpicobuff[1] = (0x1d + base_address);
    int len;
    nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
    write_chars(skpicobuff, 3);
    len = read_chars(read_data, count_of(read_data));
    skpico_config[i] = read_data[0];
    if (debug == 1) {
      printf("[%s][R%d]%02X $%02X:%02X\n", __func__, i, skpicobuff[0], skpicobuff[1], read_data[0]);
    }
  }

  skpico_exit_config_mode(debug);

  if (debug == 1) {
    print_cfg_buffer(skpico_config, count_of(skpico_config));
  }
  return;
}

void skpico_read_version(int debug, bool init)
{
  uint8_t skpico_version_result[MAX_BUFFER_SIZE] = {0};
  char skpico_version[SKPICO_VERSION] = {0};
  uint8_t skpicobuff[3] = {0x0, 0, 0};
  int len;

  char skpico_correction = 0x60;  /* { 0x70, 0x69, 0x63, 0x6F } */

  skpico_config_mode(debug);

  for (int i = 0; i < 32; i++) {

    skpicobuff[1] = (0x1e + base_address);
    skpicobuff[2] = 224 + i;
    write_chars(skpicobuff, 3);
    if (debug) printf("[%s][W]%02X $%02X:%02X\n", __func__, skpicobuff[0], skpicobuff[1], skpicobuff[2]);

    read_buffer[1] = (0x1d + base_address);
    nanosleep((const struct timespec[]){{0, 1000L}}, NULL);  /* Teeny, weeny, usleepy */
    write_chars(read_buffer, 3);
    len = read_chars(read_data, count_of(read_data));
    if (debug) printf("[%s][R]%02X $%02X:%02X\n", __func__, read_buffer[0], read_buffer[1], read_data[0]);
    skpico_version_result[i] = read_data[0];
    if (i >= 2 && i <= 5) skpico_version_result[i] |= skpico_correction;
  }
  skpico_v = (((skpico_version_result[8] - '0') * 10) + (skpico_version_result[9] - '0'));
  is_u64fw = ((skpico_version_result[11] == 0x55) ? true : false);

  skpico_leave_config_mode(debug);

  if (debug) print_cfg_buffer(skpico_version_result, count_of(skpico_version_result));
  memcpy(&skpico_version[0], &skpico_version_result, count_of(skpico_version_result) - 32);
  printf("SIDKICK-pico\n"
    "  FW version: %.*s\n"
    "  (skpico_v: %d is_u64fw: %s)\n", (int)sizeof(skpico_version), skpico_version,
    skpico_v, (is_u64fw ? "true" : "false"));
  printf("\n");
}


/* Fill skpico_config with defaults for detected firmware, run skpico_read_version() first */
static void skpico_set_default_config(void)
{
  memcpy(skpico_config, skpico_default_config, SKPICO_CONF_SIZE);
  if (is_u64fw) {
    skpico_config[10] = skpico_default_config[11];  /* Byte 10 is SID 2 volume, not its IO pin */
  }
}

void skpico_write_config(int profile, int debug)
{
  /* No init here! */
  skpico_select_profile(profile,debug);

  for (int i = 0; i < SKPICO_CONF_SIZE; i++) {
    uint8_t skpicobuff[3] = {0};
    memcpy(skpicobuff, &config_write, 3);
    skpicobuff[1] = (skpicobuff[1] + base_address);
    skpicobuff[2] = skpico_config[i];  /* config value */
    write_chars(skpicobuff, 3);
    if (debug == 1) {
      printf("[%s][W%d]%02X $%02X:%02X\n", __func__, i, skpicobuff[0], skpicobuff[1], skpicobuff[2]);
    }
  }
  /* No exit or leave here! */
}


/* -----SIDKICK-pico----- */

void print_help_skpico(void)
{
  printf("--------------------------------------------------------------------------------------------------------------------\n");
  printf("USBSID-Pico SIDKICK-pico configtool\n");
  printf("This tool should work with any SKPico PCB and firmware version, but comes without any guarantees\n");
  printf("Use at your own risk!\n");
  printf("\n");
  printf("IMPORTANT! For socket 2 to work the USBSID-Pico needs to be in 2x, 3x or 4x SID mode\n");
  printf("\n");
  printf("Usage:\n");
  printf("$ cfg_usbsid -skpico [options]\n");
  printf("--[OPTIONS]---------------------------------------------------------------------------------------------------------\n");
  printf("  -h,       --help              : Show this help message\n");
  printf("  -d,       --debug             : Prints all read write debug information\n");
  printf("  --default-config N            : Resets the SKPico to default configuration\n");
  printf("                                  N is profile number to reset (required!)\n");
  printf("  -sock     --socket            : Set the USBSID-Pico socket to use, defaults to socket 1\n");
  printf("  -addr     --base-address      : Set the USBSID-Pico base address to use\n");
  printf("  (-sock and -addr are mutually exclusive, you can choose only one)\n");
  printf("  -r N,     --read N            : Read and print SIDKICK-pico configuration\n");
  printf("                                  N is profile number to read (required!)\n");
  printf("  -w N,     --write N           : Write single config item to SIDKICK-pico (will read the current config first)\n");
  printf("                                  N is profile number to update (required!)\n");
  printf("--[MANUAL CONFIGURATION]--------------------------------------------------------------------------------------------\n");
  printf("  All the following options require '-w'\n");
  printf("  -s1       --sidone            : Change SID type to:\n");
  printf("                                  0: %s 1: %s 2: %s 3: %s 4: %s\n",
         sid_types[0], sid_types[1], sid_types[2], sid_types[3], sid_types[4]);
  printf("  -s1vol    --sidone-volume     : Change volume from 0 to 15\n");
  printf("  -s1db     --sidone-digiboost  : Change digiboost from 0 to 15\n");
  printf("  -s2       --sidtwo            : Change SID type to:\n");
  printf("                                  0: %s 1: %s 2: %s 3: %s 4: %s\n",
         sid_types[0], sid_types[1], sid_types[2], sid_types[3], sid_types[4]);
  printf("  -s2vol    --sidtwo-volume     : Change volume from 0 to 15\n");
  printf("  -s2db     --sidtwo-digiboost  : Change digiboost from 0 to 15\n");
  printf("  -io       --iopina5a8         : Change IO pin setting (A5 for USBSID-Pico) to:\n");
  printf("                                  0: %s 1: %s 2: %s 3: %s 4: %s 5: %s\n",
         sid2_address[0], sid2_address[1], sid2_address[2], sid2_address[3], sid2_address[4], sid2_address[5]);
  printf("  -clock    --clockspeed        : Change clockspeed to:\n");
  printf("                                  0: %s 1: %s 2: %s\n",
         clock_speed[0], clock_speed[1], clock_speed[2]);
  printf("  -dd       --digidetect        : Change digidetect to on or off\n");
  printf("--[NOT CONFIGURABLE]------------------------------------------------------------------------------------------------\n");
  printf("  SID panning ~ keeps the value stored on this chip\n");
  printf("  SID balance ~ keeps the value stored on this chip\n");
  printf("--[EXIT CODES]------------------------------------------------------------------------------------------------------\n");
  printf("  0 done or help, 1 board or transport failure, 2 usage error or refused\n");
  printf("--------------------------------------------------------------------------------------------------------------------\n");
}

/* Options of -skpico that work alone */
static const char * const skpico_opts[] = {
  "-sock", "--socket", "-addr", "--base-address", "-d", "-debug", "--debug", "-h", "--help",
  "--default-config", "-r", "--read", "-rv", "--read-version", "-w", "--write",
  "-dac", "--dacmode", NULL
};
/* Options of -skpico that need '-w' and a value */
static const char * const skpico_write_opts[] = {
  "-s1", "--sidone", "-s1vol", "--sidone-volume", "-s1db", "--sidone-digiboost",
  "-s2", "--sidtwo", "-s2vol", "--sidtwo-volume", "-s2db", "--sidtwo-digiboost",
  "-io", "--iopina5a8", "-clock", "--clockspeed", "-dd", "--digidetect", NULL
};

/* Report a -w value outside its range, the setting stays as read */
static void skpico_bad_value(const char *opt, int value)
{
  printf("%d is not a correct value for %s, setting unchanged\n", value, opt);
  cfg_fail(CFG_EXIT_USAGE);
}

void config_skpico(int argc, char **argv)
{
  if (argc <= 2) {
    printf("Please supply atleast 1 option\n");
    print_help_skpico();
    cfg_fail(CFG_EXIT_USAGE);
    goto exit;
  }
  if (!strcmp(argv[2], "-h") || !strcmp(argv[2], "--help") || !strcmp(argv[2], "-")) {
    print_help_skpico();
    goto exit;
  }
  int debug = 0;
  bool has_write = false;
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "-w") || !strcmp(argv[i], "--write")) has_write = true;
  }
  /* Missing '-w' values are refused before the config mode writes start */
  for (int i = 2; has_write && i < argc; i++) {
    if (arg_in(argv[i], skpico_write_opts) && value_missing(argv, i + 1)) goto exit;
  }
  /* A bad socket number is refused before any write starts */
  for (int i = 2; i < argc; i++) {
    if (!strcmp(argv[i], "-sock") || !strcmp(argv[i], "--socket")) {
      if (value_missing(argv, ++i)) goto exit;
      if (socket_number(argv[i]) == 0) {
        printf("Incorrect socket number: %s\n", argv[i]);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
    }
  }
  for (int param_count = 2; param_count < argc; param_count++) {
    if (argv[param_count][0] == '-' && !arg_in(argv[param_count], skpico_opts)) {
      if (!arg_in(argv[param_count], skpico_write_opts)) {
        printf("Unknown option '%s'\n", argv[param_count]);
        cfg_fail(CFG_EXIT_USAGE);
      } else if (!has_write) {
        printf("Option '%s' requires -w\n", argv[param_count]);
        cfg_fail(CFG_EXIT_USAGE);
      }
    }
    /* -sock and -addr are mutually exclusive! */
    if (!strcmp(argv[param_count], "-sock") || !strcmp(argv[param_count], "--socket")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      sid_socket = socket_number(argv[param_count]);  /* Checked above */
      base_address = ((sid_socket - 1) * 0x40);
    }
    if (!strcmp(argv[param_count], "-addr") || !strcmp(argv[param_count], "--base-address")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      uint8_t addr = strtol(argv[param_count], NULL, 16);
      if (addr == 0x0 || addr == 0x20 || addr == 0x40 || addr == 0x60) {
        base_address = addr;
        printf("SIDKICK-pico base address 0x%02X selected\n", base_address);
      } else {
        printf("Error, incorrect base address 0x%02X (%u)!\n", addr, addr);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
    }
    if (!strcmp(argv[param_count], "-debug") || !strcmp(argv[param_count], "--debug")) {
      debug = 1;
    }
    if (!strcmp(argv[param_count], "--default-config")) {
      int profile = ((argv[param_count+1] != NULL) && !startsWith(argv[param_count+1], "-")) ? atoi(argv[++param_count]) : 0;
      skpico_read_version(debug, true);  /* Sets is_u64fw */
      skpico_exit_reset_config_mode(debug);
      skpico_set_default_config();
      printf("Start writing default config to profile %d\n", profile);
      skpico_config_mode(debug);
      skpico_write_config(profile, debug);

      printf("Start saving default config\n");
      sleep(1);
      skpico_save_config(debug);

      printf("Extend config mode\n");
      skpico_extend_config_mode(debug);

      sleep(1);
      printf("Start reading config\n");
      skpico_read_config(profile, debug, true);
      skpico_print_cfgsettings();
    }
  }

  printf("Using USBSID-Pico socket %d with base address 0x%02X\n", sid_socket, base_address);

  for (int param_count = 2; param_count < argc; param_count++) {
    if (!strcmp(argv[param_count], "-r") || !strcmp(argv[param_count], "--read")) {
      int profile = ((argv[param_count+1] != NULL) && !startsWith(argv[param_count+1], "-")) ? atoi(argv[++param_count]) : 0;
      param_count++;
      printf("Sending reset SIDs command\n");

      printf("\n");

      skpico_read_version(debug, true);
      // if (skpico_v < 22) { skpico_exit_reset_config_mode(debug); }
      skpico_exit_reset_config_mode(debug);
      printf("Read config from profile %d\n", profile);
      skpico_read_config(profile, debug, true);
      skpico_print_cfgsettings();
      return;
    }
    if (!strcmp(argv[param_count], "-rv") || !strcmp(argv[param_count], "--read-version")) {
      param_count++;
      printf("Read version\n");
      skpico_read_version(debug, true);
      return;
    }
    if (!strcmp(argv[param_count], "-w") || !strcmp(argv[param_count], "--write")) {
      int profile = ((argv[param_count+1] != NULL) && !startsWith(argv[param_count+1], "-")) ? atoi(argv[++param_count]) : 0;
      param_count++;
      skpico_read_version(debug, true);
      skpico_exit_reset_config_mode(debug);
      printf("Write config ~ read current config from profile %d first\n", profile);
      skpico_read_config(profile, debug, true);
      skpico_exit_reset_config_mode(debug);
      skpico_print_cfgsettings();
      skpico_config_mode(debug);
      for (int param_count = 1; param_count < argc; param_count++) {
        if (!strcmp(argv[param_count], "-s1") || !strcmp(argv[param_count], "--sidone")) {
          param_count++;
          int sid = atoi(argv[param_count]);
          if (sid < 4) {
            printf("SID one from: %s to: %s\n", sid_types[skpico_config[0]], sid_types[sid]);
            skpico_config[0] = sid;
          } else {
            skpico_bad_value(argv[param_count - 1], sid);
          }
        }
        if (!strcmp(argv[param_count], "-s2") || !strcmp(argv[param_count], "--sidtwo")) {
          param_count++;
          int sid = atoi(argv[param_count]);
          if (sid < 5) {
            printf("SID two from: %s to: %s\n", sid_types[skpico_config[8]], sid_types[sid]);
            skpico_config[8] = sid;
          } else {
            skpico_bad_value(argv[param_count - 1], sid);
          }
        }
        if (!strcmp(argv[param_count], "-s1vol") || !strcmp(argv[param_count], "--sidone-volume")) {
          param_count++;
          int vol = atoi(argv[param_count]);
          if (vol >= 0 && vol <= 14) {
            printf("SID one volume from: %d to: %d\n", skpico_config[3], vol);
            skpico_config[3] = vol;
          } else {
            skpico_bad_value(argv[param_count - 1], vol);
          }
        }
        if (!strcmp(argv[param_count], "-s2vol") || !strcmp(argv[param_count], "--sidtwo-volume")) {
          param_count++;
          int vol = atoi(argv[param_count]);
          if (vol >= 0 && vol <= 14) {
            int s2volid = (is_u64fw ? 10 : 11);
            printf("SID two volume from: %d to: %d\n", skpico_config[s2volid], vol);
            skpico_config[s2volid] = vol;
          } else {
            skpico_bad_value(argv[param_count - 1], vol);
          }
        }
        if (!strcmp(argv[param_count], "-s1db") || !strcmp(argv[param_count], "--sidone-digiboost")) {
          param_count++;
          int db = atoi(argv[param_count]);
          if (db >= 0 && db <= 14) {
            printf("SID one digiboost from: %d to: %d\n", skpico_config[1], db);
            skpico_config[1] = db;
          } else {
            skpico_bad_value(argv[param_count - 1], db);
          }
        }
        if (!strcmp(argv[param_count], "-s2db") || !strcmp(argv[param_count], "--sidtwo-digiboost")) {
          param_count++;
          int db = atoi(argv[param_count]);
          if (db >= 0 && db <= 14) {
            printf("SID two digiboost from: %d to: %d\n", skpico_config[9], db);
            skpico_config[9] = db;
          } else {
            skpico_bad_value(argv[param_count - 1], db);
          }
        }
        if (!strcmp(argv[param_count], "-io") || !strcmp(argv[param_count], "--iopina5a8")) {
          param_count++;
          int io = atoi(argv[param_count]);
          if (!is_u64fw) {
            if (io < 6) {
              printf("SKPico SID 2 IO pin from: %s to: %s\n", sid2_address[skpico_config[10]], sid2_address[io]);
              skpico_config[10] = io;
            } else {
              skpico_bad_value(argv[param_count - 1], io);
            }
          } else {
            printf("Unable to set IO pin for Ultimate64 firmware versions\n");
            cfg_fail(CFG_EXIT_USAGE);
          }

        }
        if (!strcmp(argv[param_count], "-clock") || !strcmp(argv[param_count], "--clockspeed")) {
          param_count++;
          int clk = atoi(argv[param_count]);
          if (clk < 3) {
            printf("SKPico clockspeed from: %s to: %s\n", clock_speed[skpico_config[59]], clock_speed[clk]);
            skpico_config[59] = clk;
          } else {
            skpico_bad_value(argv[param_count - 1], clk);
          }
        }
        if (!strcmp(argv[param_count], "-dd") || !strcmp(argv[param_count], "--digidetect")) {
          param_count++;
          int digidetect = atoi(argv[param_count]);
          if (digidetect <= 1 ) {
            printf("Digidetect from: %s to: %s\n", enabled[skpico_config[61]], enabled[digidetect]);
            skpico_config[61] = digidetect;
          } else {
            skpico_bad_value(argv[param_count - 1], digidetect);
          }
        }
      }
      // Default & and fallback
      if (skpico_config[2] != 1) skpico_config[2] =   1;  // register read
      if (skpico_config[59] > 2) skpico_config[59] = 0;  // reset clockspeed to PAL if incorrect

      printf("Start writing config to profile %d\n", profile);
      skpico_extend_config_mode(debug);
      skpico_write_config(profile, debug);

      printf("Start saving config\n");
      skpico_save_config(debug);

      printf("Extend config mode\n");
      skpico_extend_config_mode(debug);

      sleep(1);
      printf("Start reading config from profile %d\n", profile);
      skpico_read_config(profile, debug, false);
      skpico_print_cfgsettings();
      skpico_exit_reset_config_mode(debug);

      sleep(1);
      goto exit;
      break;
    }
    /* NOTICE: Undocumented as of yet due to wonky results */
    if (!strcmp(argv[param_count], "-dac") || !strcmp(argv[param_count], "--dacmode")) {
      param_count++;
      uint8_t skpicobuff[3] = {0};
      if (value_missing(argv, param_count)) goto exit;
      if (strcmp(argv[param_count], "mono") && strcmp(argv[param_count], "stereo")) {
        printf("%s is not a DAC mode, use mono or stereo\n", argv[param_count]);
        cfg_fail(CFG_EXIT_USAGE);
      }
      if (!strcmp(argv[param_count], "mono")) {
        printf("Set SIDKICK-pico DAC mode to mono\n");
        memcpy(skpicobuff, &set_dac_mode_mono8, 3);
        write_chars(skpicobuff, 3);
      }
      if (!strcmp(argv[param_count], "stereo")) {
        printf("Set SIDKICK-pico DAC mode to stereo\n");
        memcpy(skpicobuff, &set_dac_mode_stereo8, 3);
        write_chars(skpicobuff, 3);
      }
    }
  }
exit:;
  return;
}


/* -----USBSID-Pico------ */

void print_help_separator(void)
{
  printf("------------------------------------------------------------------------------------------------------------------------\n");
  return;
}

void print_help_extended(void)
{
  printf("  -h itm,   --help item         : Show item help message, items are:\n");
  printf("                                  all,help,options,sidchips,clone,config,features,network,presets,ini,manual,midi,other\n");
  printf("                                  or the first three letters of each item\n");
  return;
}

void print_help_help(void)
{
  printf("--[HELP]----------------------------------------------------------------------------------------------------------------\n");
  printf("  -h all,   --help all          : Show full help message with all sections\n");
  print_help_extended();
  printf("  -h,       --help              : Show this help message\n");
  printf("¹ -v,       --version           : Read and print USBSID-Pico firmware version\n");
  printf("  -lb,      --list-boards       : List every attached board's serial number and exit\n");
  printf("  -b=ID,    --board=ID          : Connect to board ID (index from -lb) or serial, default first board\n");
  printf("  Exit code:                      0 done or help, 1 board or transport failure, 2 usage error or refused\n");

  return;
}

void print_help_options(void)
{
  printf("--[OPTIONS]-------------------------------------------------------------------------------------------------------------\n");
  printf("  -reboot,  --reboot-usp        : Reboot USBSID-Pico\n");
  printf("  -boot,    --bootloader        : Reboot USBSID-Pico to the bootloader for firmware upload\n");
  printf("  -skpico   --sidkickpico       : Enter SIDKICK-pico config mode (skips any non skpico command following this command)\n");

  return;
}

void print_help_sidchips(void)
{
  printf("--[CHIP/SIDS]-----------------------------------------------------------------------------------------------------------\n");
  printf("  -sidtest N                    : Run SID test routine on available SID's\n");
  printf("                                  0: All, 1: 0x00, 2: 0x20, 3: 0x40, 4: 0x60\n");
  printf("  -stoptests                    : Interrupt and stop any running tests\n");
  printf("¹ -auto N,  --auto-detect-all N : Send run autodetection routine command to device and reboot\n");
  printf("                                  0: Save, load and apply config\n");
  printf("                                  1: Save to flash and reboot (default if not supplied)\n");
  printf("¹ -dsid N,  --detect-sid-types N: Send SID autodetect command to device, returns the config as with '-r' afterwards\n");
  printf("                                  Leave N empty for sid detection in both sockets (updates but does not save config)\n");
  printf("                                  Provide N to detect with a method below (does not update config, logs to uart)\n");
  printf("                                  0: Voice 3 oscillator detection routine\n");
  printf("                                  1: Voice 3 waveform detection routine\n");
  printf("                                  2: Reflex detection routine\n");
  printf("                                  3: Voice 3 delayed waveform detection routine (Some clones)\n");
  printf("¹ -dclone,  --detect-clone-types: Send clone autodetect command to device, returns the config as with '-r' afterwards\n");
  printf("                                  Clone chip type and capability commands: see `-h clone`\n");

  return;
}

void print_help_clone(void)
{
  printf("--[CLONE CHIPS]---------------------------------------------------------------------------------------------------------\n");
  printf("  Needs firmware with clone commands. S = socket 1 or 2, N = SID 1 or 2 in that socket\n");
  printf("¹ --clone-caps [S [N]]          : Show what the clone chip of each SID can do: chip, SID types, variants, persistence, flags\n");
  printf("                                  No arguments lists all four SID's, S alone lists both SID's of that socket\n");
  printf("¹ --clone-set-type S N TYPE [VARIANT]\n");
  printf("                                : Set SID type of a clone chip and update the board config\n");
  printf("                                  TYPE: 6581, 8580 or fmopl (or 3, 2, 4), no fmopl for a SKPico with Ultimate64 firmware\n");
  printf("                                  VARIANT: 0 (default, chip default) to 7 or a name, default 0\n");
  printf("                                  Names: digiboost (SKPico 8580), r2 r3 r4 r4ar (SIDEmu 6581), r5 (SIDEmu 8580),\n");
  printf("                                  custom1 custom2 custom3 (SIDEmu)\n");
  printf("¹ --clone-sync [MASK]           : Save clone chips that need an explicit save and save the board config\n");
  printf("                                  MASK bit 0 socket 1, bit 1 socket 2, 0 or empty for both\n");
  printf("                                  Prints the status of each SID, not selected sockets are shown as such\n");
  printf("¹ --clone-keys [CHIP]           : List settings keys, values and flags of the clone chips, needs no board\n");
  printf("                                  CHIP: pdsid, armsid, arm2sid, skpico, sidemu, fpgasid, backsid, tesid, no argument lists all\n");
  printf("¹ --clone-get S N [KEY ...|all] : Read settings of the clone chip, prints KEY=VALUE lines, no key or 'all' reads every key\n");
  printf("                                  The values are valid input for --clone-set, read only keys are refused there\n");
  printf("¹ --clone-set S N KEY=VALUE ... : Set settings of the clone chip, all pairs in one session, each is read back and verified\n");
  printf("                                  Live only: the chip keeps them in RAM, there is no flash save except '--clone-sync'\n");
  printf("                                  VALUE: a name or a number, a bare number is the index of a name, for example\n");
  printf("                                  `--clone-set 1 1 filter-8580-central=6khz` or `osc2=off pot-smoothing-x=5`\n");
  printf("                                  Type keys (type, model, sid1-type, sid2-type, sidS-quick-type, filter) go through the firmware type command, never a bus write\n");
  printf("                                  SKPico, FPGASID: N is ignored, key name picks SID. SKPico writes the whole 64 byte profile live (never flash),\n");
  printf("                                  keys differ on Ultimate64 firmware (fm-volume, sid2-volume), FPGASID is never stored, its sid2- keys need FPGA revision 7\n");
  printf("                                  SKPico sid2-type 4 and up: regular firmware fmopl fm-passive, Ultimate64 firmware 6581-pst 8580-pst 8580-boost-pst\n");
  printf("                                  Ultimate64 firmware writes sid2-type none and pst values with the profile (no FMOpl),\n");
  printf("                                  board config keeps its SID 2 type\n");
  printf("                                  SKPico fw-version is the version string, Ultimate64 firmware shows /UDAC64 or /UPWM64\n");
  printf("                                  TESID keys are write only and lost at power off, the alt- keys go in one write,\n");
  printf("                                  the ones not given are sent as off\n");
  printf("  --clone-dry-run                 : Modifier for get, set, set-type and sync: print the register sequence, send nothing\n");
  printf("  --clone-chip NAME               : Chip for the keys, with --clone-dry-run no board is needed (offsets are shown relative to chip base)\n");
  printf("                                  With a board this chip must match the socket's chip type, else nothing is sent\n");
  printf("  Raw access: chip, acknowledged config, mirror state and chip identity are checked before a sequence.\n");
  printf("  Raw reads wait at most 500 ms for a reply, a read without reply fails its command (exit 1), exit steps still run.\n");
  printf("  Press Ctrl+C once to stop after the current step and twice to end this tool.\n");
  printf("  Before a type change or sync the board is probed, a busy board (config awaiting '-ack', SID tests,\n");
  printf("  reset or pause, a heavy operation) gets nothing sent. A type change can take several seconds.\n");
  printf("  Combine:                        `cfg_usbsid --clone-set-type 1 1 8580 --clone-sync`\n");
  printf("  Save:                           Use '--clone-sync', not '-s', to store clone chip type changes\n");
  printf("                                  The type is set in chip and board config together, do not set it with '-w'\n");
  printf("  Exit code:                      0 ok, 1 failure (firmware status not OK, no reply), 2 refused or bad argument (nothing sent)\n");
  printf("                                  A failing clone option ends the run, later options are not executed\n");

  return;
}

void print_help_config(void)
{
  printf("--[CONFIG]--------------------------------------------------------------------------------------------------------------\n");
  printf("¹ -r,       --read-config       : Read and print USBSID-Pico config settings\n");
  printf("¹ -rc,      --read-clock-speed  : Read and print USBSID-Pico SID clock speed\n");
  printf("¹ -rs,      --read-sock-config  : Read and print USBSID-Pico socket config settings only\n");
  printf("¹ -rn,      --read-num-sids     : Read and print USBSID-Pico configured number of SID's only\n");
  printf("¹ -ack,     --acknowledge       : Acknowledge the configuration to apply socket voltage (v1.5+ only!)\n");
  printf("                                  __MAKE SURE YOU READ AND VERIFY THE CONFIG FIRST!__  (v1.5+ only!)\n");
  printf("¹ -a,       --apply-config      : Apply the current config settings (from USBSID-Pico memory) that you changed with '-w'\n");
  printf("¹ -s,       --save-config       : Send the save config command to USBSID-Pico\n");
  printf("  -sr,      --save-reboot       : Send the save config command to USBSID-Pico and reboot it\n");
  printf("¹ -rl,      --reload-config     : Reload the config stored in flash, does not return anything\n");
  printf("¹           --config-defaults   : Reset USBSID-Pico config to defaults\n");
  printf("                                  Add optional positional argument `1` to reboot USBSID-Pico afterwards\n");
  printf("  Combine:                        `cfg_usbsid -r -rc -rs -rn` or `cfg_usbsid -a -s`\n");
  printf("  Save:                           '-s' saves once after all other commands, wherever it is given\n");
  printf("                                  Saved by each command itself: -lc, -sau, -sad, -pad, -ack, -sapp and the presets\n");
  printf("                                  Needs '-s': -sc, -tau, -lau, -flip, -dsid, -dclone, -inband and all '-w' settings\n");
  printf("                                  Has its own save: WiFi/NSD with -wapply, USB network/NSD with -unapply, MIDI with -mss\n");

  return;
}

void print_help_features(void)
{
  printf("--[FEATURES]------------------------------------------------------------------------------------------------------------\n");
  printf("¹ -mute                         : Mute all SID's\n");
  printf("¹ -unmute                       : Umute all SID's\n");
  printf("¹ -reset,   --reset-sids        : Reset all SID's\n");
  printf("¹ --reset-sid-registers         : Reset all SID registers\n");
  printf("¹ -flip,    --hotflip-sockets   : (Hot)Flip sockets SocketOne becomes SocketTwo, SocketTwo becomes SocketOne\n");
  printf("¹ -sc N,    --set-clock N       : Set and apply USBSID-Pico SID clock speed\n");
  printf("                                  0: %d (Default), 1: %d (PAL), 2: %d (NTSC),\n",
    CLOCK_DEFAULT, CLOCK_PAL, CLOCK_NTSC);
  printf("                                  3: %d (DREAN), 4: %d (NTSC2)\n",
    CLOCK_DREAN, CLOCK_NTSC2);
  printf("  -lclk N,  --link-clock N      : Link clock to the external clock input, board reboots on change: 1/0\n");
  printf("¹ -lc N,    --lock-clockrate N  : Lock and save the clock rate from changing: True (1) False (0)\n");
  printf("¹ -tau,     --toggle-audio      : Toggle the mono/stereo audio switch (PCB v1.3+ only!)\n");
  printf("¹ -sau,     --set-audio N       : Set and save the mono/stereo audio switch (PCB v1.3+ only!)\n");
  printf("                                  0: %s, 1:%s\n", mono_stereo[0], mono_stereo[1]);
  printf("¹ -lau N,   --lock-audio N      : Lock and the audio switch in it's current state until reboot: True (1) False (0)\n");
  printf("¹ -sad N,   --sock-autodetect N : Disable/enable and save the automatic socket change detection on boot (PCBv1.5+ only!)\n");
  printf("                                  0: %s, 1:%s\n", enabled[0], enabled[1]);
  printf("¹ -pad N,   --preset-detect N   : Disable/enable and save the silent automatic socket detection on preset selection\n");
  printf("                                  0: %s, 1:%s\n", enabled[0], enabled[1]);
  printf("  -rxring N, --rx-ring N        : Disable/enable and save the USB RX ringbuffer, board reboots on change\n");
  printf("                                  0: Disabled, 1:Enabled\n");
  printf("¹ -inband N, --in-band N        : Disable/enable in-band config mode, add '-s' to save (firmware 0.9.1+)\n");
  printf("                                  0: Disabled (default), 1:Enabled\n");
  printf("                                  Off by default, needed for C64 config PRG over SID registers\n");
  printf("                                  While on, any SID tune or program can change board config\n");
  printf("  Combine:                        `cfg_usbsid -sc 1 -lc 1 -sau 1 -sad 1 -pad 1`\n");

  return;
}

void print_help_network_wifi(void)
{
  printf("--[NETWORK WIFI/BLUETOOTH]-(ONLY AVAILABLE ON _W PICO'S!)---------------------------------------------------------------\n");
  printf("¹ -wifis,   --wifi-status       : Read and print WiFi link / NSD session status and RSSI (and WiFi state / IP if supported)\n");
  printf("¹ -rnc,     --read-net-config   : Read and print WiFi/NSD/Bluetooth network config (and IP if supported)\n");
  printf("¹ -ssid S,  --wifi-ssid S       : Set the WiFi SSID to S\n");
  printf("¹ -psk P,   --wifi-psk P        : Set the WiFi PSK/password to P (write-only, never read back)\n");
  printf("¹ -host H,  --wifi-hostname H   : Set the hostname to H (WiFi or USB network)\n");
  printf("¹ -wen N,   --wifi-enable N     : Enable (1) or Disable (0) WiFi\n");
  printf("¹ -bten N,  --bt-nsd-enable N   : Enable (1) or Disable (0) Bluetooth Network SID Device (SPP transport)\n");
  printf("¹ -wapply,  --wifi-apply        : Persist the network config (WiFi/NSD) to flash and apply live\n");
  printf("¹ -wforget, --wifi-forget       : Erase stored WiFi credentials and reset network config to defaults\n");
  printf("  Combine:                        every option above, `-wapply` last to persist and apply, for example\n");
  printf("                                  `cfg_usbsid -ssid NAME -psk PASS -host usbsid -wen 1 -wapply`\n");

  return;
}

void print_help_network_nsd(void)
{
  printf("--[NETWORK NSD]-(REQUIRES NSD SUPPORT IN THE FIRMWARE)------------------------------------------------------------------\n");
  printf("¹ -nsden N, --nsd-enable N      : Enable (1) or Disable (0) Network SID Device (NSD)\n");
  printf("¹ -discen N,--disc-enable N     : Enable (1) or Disable (0) UDP discovery, applied live, persisted by -wapply or -unapply\n");
  printf("¹ -nsdp N,  --nsd-port N        : Set the Network SID Device port to N\n");
  printf("  Persist with `-wapply` (WiFi) or `-unapply` (USB network), for example\n");
  printf("                                  `cfg_usbsid -nsden 1 -discen 1 -nsdp 6581 -wapply`\n");

  return;
}

void print_help_network_usb(void)
{
  printf("--[NETWORK USB]-(ONLY AVAILABLE ON PICO2 FIRMWARE WITH USB NETWORK SUPPORT!)--------------------------------------------\n");
  printf("¹ -unen N,  --usbnet-enable N   : Disable/enable and save the USB network interface, board reboots on change\n");
  printf("                                  0: Disabled (default), 1:Enabled\n");
  printf("¹ -unipm <server|dhcp|static>,\n");
  printf("    --usbnet-ip-mode M          : Set the USB network (NCM) IP mode (or 2/0/1), persisted and applied by -unapply\n");
  printf("                                  server (default): board 192.168.65.1/24, serves the USB link only\n");
  printf("                                  Every board uses 192.168.65.1: enable it on one board per computer in server mode\n");
  printf("                                  dhcp: needs a host bridge from the USB net interface to a LAN\n");
  printf("                                  static: needs host routing/proxy ARP or a bridge (set addresses with -unst)\n");
  printf("                                  Do not bridge the USB net interface into a LAN while in server mode\n");
  printf("¹ -unst I,N,G,\n");
  printf("    --usbnet-static I,N,G       : Set the USB network (NCM) static IP, netmask and gateway (dotted, gateway optional),\n");
  printf("                                  persisted and applied by -unapply\n");
  printf("¹ -unipc,   --usbnet-ipcfg      : Read and print the USB network (NCM) IP mode and stored static IP config\n");
  printf("¹ -unapply, --usbnet-apply      : Persist the network config (USB network/NSD) to flash and apply live, same as -wapply\n");
  printf("¹ -unforget,--usbnet-forget     : Reset the network config to defaults and persist it, same as -wforget\n");
  printf("  Combine:                        `cfg_usbsid -unipm static -unst 192.168.65.2,255.255.255.0 -unapply`\n");

  return;
}

void print_help_network(void)
{
  print_help_network_wifi();
  print_help_network_nsd();
  print_help_network_usb();

  return;
}

void print_help_presets(void)
{
  printf("--[PRESETS]-------------------------------------------------------------------------------------------------------------\n");
  printf("  -single,  --single-sid        : Socket 1 enabled @ single SID, Socket 2 disabled\n");
  printf("  -single2, --single-sid-s2     : Socket 1 disabled, Socket 2 enabled @ single SID\n");
  printf("  -dual,    --dual-sid          : Socket 1 enabled @ single SID, Socket 2 enabled @ single SID\n");
  printf("  -duals1,  --dual-sid-socket1  : Socket 1 enabled @ dual SID, Socket 2 disabled\n");
  printf("  -duals2,  --dual-sid-socket2  : Socket 1 disabled, Socket 2 enabled @ dual SID\n");
  printf("  -triple1, --triple-sid1       : Socket 1 enabled @ dual SID, Socket 2 enabled @ single SID\n");
  printf("  -triple2, --triple-sid2       : Socket 1 enabled @ single SID, Socket 2 enabled @ dual SID\n");
  printf("  -quad,    --quad-sid          : Socket 1 enabled @ dual SID, Socket 2 enabled @ dual SID\n");
  printf("  -mirrored,--mirrored-sid      : Socket 1&2 enabled @ single SID, each socket receives the same writes\n");
  printf("  -dualmirror                   : Socket 1&2 enabled @ dual SID, each socket receives the same writes\n");
  printf("  -dualflipped                  : Socket 1&2 enabled @ single SID, Socket 2 is primary socket\n");
  printf("  -quadflipped                  : Socket 1&2 enabled @ dual SID, Socket 2 is primary socket\n");
  printf("  -quadmixed                    : Socket 1&2 enabled @ dual SID, Mix up the SID addresses\n");
  printf("  (Quad SID only!)                Socket 1 SIDS @ $00 & $40, Socket 2 SIDS @ $20, $60 \n");
  printf("  -qflipmixed                   : Socket 1&2 enabled @ dual SID, Socket 2 is primary socket & Mix up the SID addresses\n");
  printf("  (Quad SID only!)                Socket 1 SIDS @ $20 & $60, Socket 2 SIDS @ $00, $40 \n");

  return;
}

void print_help_ini(void)
{
  printf("--[INI FILE CONFIGURATION]----------------------------------------------------------------------------------------------\n");
  printf("  -default, --default-ini       : Generate an ini file with default USBSID-Pico config named `USBSID-Pico-cfg.ini`\n");
  printf("  -export F,--export-config F   : Read config from USBSID-Pico and export it to provided ini file or default in\n");
  printf("                                  current directory when not provided\n");
  printf("  -import F,--import-config F   : Read config from provided ini file, write to USBSID-Pico, send save command\n");
  printf("                                  and read back config for a visual confirmation\n");

  return;
}

void print_help_manual(void)
{
  printf("--[MANUAL CONFIGURATION]------------------------------------------------------------------------------------------------\n");
  printf("  All the following options require '-w'\n");
  printf("  Please do not forget to use '-a' or '-s' after writing config settings manually\n");
  printf("  this is required for the settings to have any effect after a change\n");
  printf("  -c N,     --sid-clock N       : Change SID clock to\n");
  printf("                                  0: %d (Default), 1: %d (PAL), 2: %d (NTSC),\n",
    CLOCK_DEFAULT, CLOCK_PAL, CLOCK_NTSC);
  printf("                                  3: %d (DREAN), 4: %d (NTSC2)\n",
    CLOCK_DREAN, CLOCK_NTSC2);
  printf("  -l N,     --lockclockrate N   : Lock the clock rate from changing: True (1) False (0)\n");
  printf("  -led N,   --led-enabled N     : LED is Enabled (1) or Disabled (0)\n");
  printf("  -lbr N,   --led-breathe N     : LED idle breathing is Enabled (1) or Disabled (0)\n");
  printf("  -rgb N,   --rgb-enabled N     : RGBLED is Enabled (1) or Disabled (0)\n");
  printf("  -rgbbr N  --rgb-breathe N     : RGBLED idle breathing is Enabled (1) or Disabled (0)\n");
  printf("  -rgbsid N,--rgb-sidtouse N    : Set the SID number that RGBLED uses (1, 2, 3 or 4)\n");
  printf("  -br N,    --rgb-brightness N  : Set the RGBLED Brightness to N (0 ~ 255)\n");
  printf("  -fm N,    --fmopl-enabled N   : FMOpl is Enabled (1) or Disabled (0)\n");
  printf("                                  1: use the SID typed FMOpl in board config, sent after other settings,\n");
  printf("                                  exit with code 2 and a warning when no SID can hold it. 0: clear FMOpl\n");
  printf("  -au ,     --audio-switch N    : Set the mono/stereo audio switch (PCB v1.3+ only!)\n");
  printf("                                  0: %s, 1:%s\n", mono_stereo[0], mono_stereo[1]);
  printf("  -la N,    --lockaudio N       : Lock the audio switch from being changed: True (1) False (0)\n");
  printf("  -inband N, --in-band N        : In-band config mode is Enabled (1) or Disabled (0), firmware 0.9.1+\n");
  printf("                                  Off by default, needed for C64 config PRG over SID registers\n");
  printf("                                  While on, any SID tune or program can change board config\n");
  printf("  -sock N,  --socket N          : Configure socket N ~ 1 or 2\n");
  printf("  The following options additionally require '-sock N'\n");
  printf("  Note that you can only configure 1 socket at a time!\n");
  printf("  -en N,    --enabled N         : Socket is Enabled (1) or Disabled (0)\n");
  printf("  -ds N,    --dualsid N         : DualSID is On (1) or Off (0)\n");
  printf("  -chip N,  --chiptype N        : Set the socket chiptype to:\n");
  for (size_t i = 0; i < count_of(chiptypes); i++) {
    if ((i % 5) == 0) printf("                                  ");
    printf("%zu: %s", i, chiptypes[i]);
    printf((((i % 5) == 4) || (i == (count_of(chiptypes) - 1))) ? "\n" : ", ");
  }
  printf("  -sid1 N,  --sid1type N        : Set the 1st SID type for this socket to:\n");
  printf("  -sid2 N,  --sid2type N        : Set the 2nd SID type for this socket to:\n");
  printf("                                  0: %s, 1: %s, 2: %s, 3: %s, 4: %s\n",
         sidtypes[0], sidtypes[1], sidtypes[2], sidtypes[3], sidtypes[4]);
  printf("                                  (FMOpl is refused on SID 1 of a SKPico socket)\n");
  printf("  -a1 N,    --as-one N          : Socket 2 mirrors socket 1 (Socket 2 setting only!)\n");
  printf("                                  Enabled (1) or Disabled (0)\n");
  printf("  Combine:                        `cfg_usbsid -w -c 1 -led 1 -rgb 1 -br 64 -a`\n");
  printf("                                  `cfg_usbsid -w -sock 1 -en 1 -chip 1 -a`\n");

  return;
}

void print_help_midi(void)
{
  printf("--[MIDI]----------------------------------------------------------------------------------------------------------------\n");
  printf("¹ -mls,     --midi-load-state   : Load the saved MIDI config (channels, patches, arp tables, CC map) from flash\n");
  printf("¹ -mss,     --midi-save-state   : Save the current MIDI config to flash\n");
  printf("¹ -mrs,     --midi-reset-state  : Reset the MIDI config to defaults and erase all saved MIDI config slots\n");
  printf("¹ -mui N [GPIO], --midi-uart-in N [GPIO]: Set MIDI UART in off (0) or on (1), default GPIO 17 (RP2350A only!)\n");
  printf("                                  The board saves and reboots when the setting changes\n");
  printf("¹ -sapp N,  --set-c64-app N     : Set and save the embedded C64 MIDI app (embedded emulator only!)\n");
  printf("                                  0: %s, 1: %s\n", c64_midiapps[0], c64_midiapps[1]);
  printf("¹ -startapp [N], --start-c64-app: Start the configured C64 MIDI app (embedded emulator only!)\n");
  printf("                                  With N: stop a running app and start app N without saving\n");
  printf("¹ -stopapp,    --stop-c64-app   : Stop the configured C64 MIDI app (embedded emulator only!)\n");
  printf("¹ -restartapp, --restart-c64-app: Restart the configured C64 MIDI app (embedded emulator only!)\n");
  printf("  Combine:                        `cfg_usbsid -startapp 1`\n");

  return;
}

void print_help_other(void)
{
  printf("--[OTHER]---------------------------------------------------------------------------------------------------------------\n");
  printf("¹ -d,       --debug             : Enable debug prints\n");
  printf("  -configr N                    : Read back N bytes from a write config command, use _before_ `-config`\n");
  printf("                                  Example: `cfg_usbsid -configr 1 -config CMD`\n");
  printf("  -config   --config-command    : Send custom config command, requires followup hex strings\n");
  printf("  -command                      : Send arbitrary command in hex, requires followup hex strings\n");

  return;
}

void print_help_all(void)
{
  print_help_help();
  print_help_options();
  print_help_sidchips();
  print_help_clone();
  print_help_config();
  print_help_features();
  print_help_network();
  print_help_presets();
  print_help_ini();
  print_help_manual();
  print_help_midi();
  print_help_other();

  return;
}

void print_help(const char * help)
{
  print_help_separator();
  printf("USBSID-Pico commandline configtool\n");
  printf("For the tool to work correct, this tool requires firmware v0.2.4 and up\n");
  printf("\n");
  printf("Usage:\n");
  printf("$ cfg_usbsid [arguments]\n");
  printf("\n");
  printf("Some commands can be combined in a single call, there is no need to run the tool once per command.\n");
  printf("Commands marked with a ¹ can be combined and run in the order given, for example:\n");
  printf("  $ cfg_usbsid -sc 1 -lc 1 -sau 1 -s\n");
  printf("Commands without a ¹ run alone or must come last, they end a run or reboot the board.\n");
  printf("A '-s' is deferred: it saves once after all other commands, wherever it is given.\n");
  printf("\n");

  if (help != NULL) {
    // const char *argument_to_check = help;
    int help_idx = -1;
    for (int i = 0; i < menu_count; i++) {
      if ((strcmp(help_args[i], help) == 0) || /* Full string match */
          (strncmp(help_args[i], help, 3) == 0)) {  /* First three character partial string match */
        help_idx = i;
        help_menus[help_idx]();
        print_help_separator();
        return;
      }
    }
    printf("Incorrect or unparsable help option!\n");
    cfg_fail(CFG_EXIT_USAGE);
    printf("--[USAGE]-------------------------------------------------------------------------------------------------------------\n");
    print_help_extended();
    print_help_separator();
  } else {
    print_help_help();
    print_help_separator();
  }

  return;
}

/* Deferred '-s': runs once after all other commands, or before a command that reboots the board */
static bool pending_save = false;

/**
 * @brief: Send the deferred save config command when '-s' was given.
 *
 */
static void flush_pending_save(void)
{
  if (!pending_save) return;
  pending_save = false;
  printf("Sending save config command\n");
  save_config(0);
  return;
}

/* Options consumed by '-w', each takes a value */
static const char * const write_opts[] = {
  "-c", "--sid-clock", "-au", "--audio-switch", "-la", "--lockaudio", "-rxring", "--rx-ring",
  "-inband", "--in-band",
  "-fm", "--fmopl-enabled", "-led", "--led-enabled", "-lbr", "--led-breathe",
  "-rgb", "--rgb-enabled", "-rgbbr", "--rgb-breathe", "-br", "--rgb-brightness",
  "-rgbsid", "--rgb-sidtouse", "-sock", "--socket", NULL
};
/* Options consumed by '-w' with '-sock' */
static const char * const socket_opts[] = {
  "-test", "--test", "-a1", "--as-one", "-en", "--enabled", "-ds", "--dualsid",
  "-chip", "--chiptype", "-sid1", "--sid1type", "-sid2", "--sid2type", NULL
};
/* Option consumed by '-w' with '-c' */
static const char * const clock_opts[] = { "-l", "--lockclockrate", NULL };

/* True when either name is on the command line */
static bool has_arg(int argc, char **argv, const char *a, const char *b)
{
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], a) || !strcmp(argv[i], b)) return true;
  }
  return false;
}

/**
 * @brief: Report an option no branch of config_usbsidpico() handled. Options
 *   that '-w' reads and plain values pass.
 *
 */
static void check_unhandled(int argc, char **argv, const char *arg)
{
  if (arg[0] != '-') return;
  const bool w = has_arg(argc, argv, "-w", "--write-config");
  const char *needs = NULL;
  if (arg_in(arg, write_opts)) {
    if (!w) needs = "-w";
  } else if (arg_in(arg, socket_opts)) {
    if (!w || !has_arg(argc, argv, "-sock", "--socket")) needs = "-w -sock N";
  } else if (arg_in(arg, clock_opts)) {
    if (!w || !has_arg(argc, argv, "-c", "--sid-clock")) needs = "-w -c N";
  } else {
    printf("Unknown option '%s'\n", arg);
    cfg_fail(CFG_EXIT_USAGE);
    return;
  }
  if (needs == NULL) return;
  printf("Option '%s' requires %s\n", arg, needs);
  cfg_fail(CFG_EXIT_USAGE);
}

void config_usbsidpico(int argc, char **argv)
{
  const int full_argc = argc;  /* '-configr' lowers argc */
  for (int param_count = 1; param_count < argc; param_count++) {
    if (!strcmp(argv[param_count], "-h") || !strcmp(argv[param_count], "--help")) {
      pending_save = false;
      const int code = cfg_exit_code;  /* argv[2] is not always a help item */
      print_help(argv[2]);
      cfg_exit_code = code;
      break;
    }

    if (!strcmp(argv[param_count], "-v") || !strcmp(argv[param_count], "--version")) {
      printf("Reading firmware version: ");
      read_version(USBSID_VERSION, 1);
      print_version_int();
      printf("Reading PCB version: ");
      read_version(US_PCB_VERSION, 1);
      continue;
    }

    if (!strcmp(argv[param_count], "-d") || !strcmp(argv[param_count], "--debug")) {
      debug = 1;
      continue;
    }

    if (!strcmp(argv[param_count], "-sidtest")) {
      int testno = 0;
      param_count++;
      if (param_count == argc) {
        printf("No sidnumber given, testing all available SID's!\n");
      } else {
        testno = atoi(argv[param_count++]);
      }
      if (testno < 0 || testno > 4) {
        printf("%d is not a correct SID test number!\n", testno);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      const char * sidaddr[] = {"0x00","0x20","0x40","0x60"};
      printf("Starting SID test for %s%s\n", (testno == 0 ? "all SID's" : "SID at address: "), (testno == 0 ? " " : sidaddr[testno-1]));
      if (testno == 0)
        write_config_command(0x52,0,0,0,0);
      if (testno == 1)
        write_config_command(0x53,0,0,0,0);
      if (testno == 2)
        write_config_command(0x54,0,0,0,0);
      if (testno == 3)
        write_config_command(0x55,0,0,0,0);
      if (testno == 4)
        write_config_command(0x56,0,0,0,0);
      return;
    }

    if (!strcmp(argv[param_count], "-stoptests")) {
      printf("Sending stop SID test command to USBSID-Pico\n");
      write_config_command(0x59,0,0,0,0);
      return;
    }

    if (!strcmp(argv[param_count], "--config-defaults")) {
      printf("Reset USBSID-Pico config to defaults\n");
      int reboot = ((argv[param_count+1] != NULL) && !startsWith(argv[param_count+1], "-")) ? atoi(argv[++param_count]) : 0;
      if (reboot) flush_pending_save();
      write_config_command(RESET_CONFIG, reboot, 0 ,0 ,0);
      if (reboot) goto exit; /* Board reboots, nothing after this can run */
      continue;
    }
    if (!strcmp(argv[param_count], "-single") || !strcmp(argv[param_count], "--single-sid")) {
      printf("Set USBSID-Pico config to single SID @ Socket One\n");
      write_config_command(SINGLE_SID, 0, 0, 0, 0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-single2") || !strcmp(argv[param_count], "--single-sid-s2")) {
      printf("Set USBSID-Pico config to single SID @ Socket Two\n");
      write_config_command(SINGLE_SID, 1, 0, 0, 0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-dual") || !strcmp(argv[param_count], "--dual-sid")) {
      printf("Set USBSID-Pico config to dual SID\n");
      write_config_command(DUAL_SID, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-duals1") || !strcmp(argv[param_count], "--dual-sid-socket1")) {
      printf("Set USBSID-Pico config to dual SID in socket one\n");
      write_config_command(DUAL_SOCKET1, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-duals2") || !strcmp(argv[param_count], "--dual-sid-socket2")) {
      printf("Set USBSID-Pico config to dual SID in socket two\n");
      write_config_command(DUAL_SOCKET2, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-triple1") || !strcmp(argv[param_count], "--triple-sid1")) {
      printf("Set USBSID-Pico config to triple SID socket one\n");
      write_config_command(TRIPLE_SID, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-triple2") || !strcmp(argv[param_count], "--triple-sid2")) {
      printf("Set USBSID-Pico config to triple SID socket two\n");
      write_config_command(TRIPLE_SID_TWO, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-quad") || !strcmp(argv[param_count], "--quad-sid")) {
      printf("Set USBSID-Pico config to quad SID\n");
      write_config_command(QUAD_SID, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-mirrored") || !strcmp(argv[param_count], "--mirrored-sid")) {
      printf("Set USBSID-Pico config to single -> dual mirrored SID\n");
      write_config_command(MIRRORED_SID, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-dualmirror")) {
      printf("Set USBSID-Pico config to single -> dual mirrored SID\n");
      write_config_command(MIRRORED_SID, 1, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-dualflipped")) {
      printf("Set USBSID-Pico DUAL_FLIPPED to flipped Socket One <-> Two\n");
      write_config_command(DUAL_FLIPPED, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-quadflipped")) {
      printf("Set USBSID-Pico config to flipped Socket One <-> Two\n");
      write_config_command(QUAD_FLIPPED, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-quadmixed")) {
      write_config_command(QUAD_MIXED, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-qflipmixed")) {
      write_config_command(QUAD_FLIPMIX, 0, 0 ,0 ,0);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-flip") || !strcmp(argv[param_count], "--hotflip-sockets")) {
      printf("Hot-flip USBSID-Pico sockets One <-> Two\n");
      write_config_command(HOTFLIP_SOCKETS, 0, 0 ,0 ,0);
      continue;
    }

    if (!strcmp(argv[param_count], "-r") || !strcmp(argv[param_count], "--read-config")) {
      apply_default_socket_settings();
      if (debug == 1) {
        printf("Printing default config\n");
        print_config();
      }
      printf("Reading config\n");
      read_version(US_PCB_VERSION, 0);
      read_version(USBSID_VERSION, 0);
      read_config();
      printf("Printing config\n");
      print_config();
      for (int pc = 1; pc < argc; pc++ ) {
        if (!strcmp(argv[pc], "-d")) debug = 1;
      }
      if (debug) print_socket_config();
      continue;
    }
    if (!strcmp(argv[param_count], "-rc") || !strcmp(argv[param_count], "--read-clock-speed")) {
      printf("Reading SID clock speed\n");
      read_sid_clockspeed();
      printf("Printing SID clock speed\n");
      print_sid_clockspeed();
      continue;
    }
    if (!strcmp(argv[param_count], "-sc") || !strcmp(argv[param_count], "--set-clock")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int clockrate = atoi(argv[param_count]);
      if(clockrate >= count_of(clockrates)) {
        printf("%d is not a correct clockrate option!\n", clockrate);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set SID clockrate to %d\n", clockrates[clockrate]);
      write_config_command(SET_CLOCK, clockrate, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-lc") || !strcmp(argv[param_count], "--lock-clockrate")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int lock = atoi(argv[param_count]);
      if(lock > 1) {
        printf("%d is not a correct lock clockrate option!\n", lock);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Locking and saving the clockrate from being changed\n");
      write_config_command(LOCK_CLOCK, lock, 0x1, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-rs") || !strcmp(argv[param_count], "--read-sock-config")) {
      apply_default_socket_settings();
      if (debug == 1) {
        printf("Printing default socket config\n");
        print_socket_config();
      }
      printf("Reading socket config\n");
      read_socket_config();
      printf("Printing socket config\n");
      print_socket_config();
      continue;
    }
    if (!strcmp(argv[param_count], "-rn") || !strcmp(argv[param_count], "--read-num-sids")) {
      printf("Reading number of SID's\n");
      write_config_command(READ_NUMSIDS, 0x0, 0x0, 0x0, 0x0);
      int len;
      len = read_chars(read_data, count_of(read_data));
      if (debug == 1) printf("Read %d byte of data, byte 0 = %02X\n", len, read_data[0]);
      printf("USBSID-Pico is configured to use %d SID's\n", read_data[0]);
      continue;
    }
    if (!strcmp(argv[param_count], "-ack") || !strcmp(argv[param_count], "--acknowledge")) {
      printf("Acknowledging the detected/current configuration!\n");
      write_config_command(CONFIG_ACK, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-tau") || !strcmp(argv[param_count], "--toggle-audio")) {
      printf("Toggling mono/stereo audio switch\n");
      write_config_command(TOGGLE_AUDIO, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-sau") || !strcmp(argv[param_count], "--set-audio")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int sw = atoi(argv[param_count]);
      printf("Set mono/stereo audio switch to '%s' and save config\n", mono_stereo[sw]);
      write_config_command(SET_AUDIO, sw, 0x1, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-lau") || !strcmp(argv[param_count], "--lock-audio")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int lock = atoi(argv[param_count]);
      if(lock > 1) {
        printf("%d is not a correct lock audio switch option!\n", lock);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Lock audio switch from being changed set to '%s'\n", truefalse[lock]);
      write_config_command(LOCK_AUDIO, lock, 0x0, 0x0, 0x0);
      continue;
    }

    if (!strcmp(argv[param_count], "-mls") || !strcmp(argv[param_count], "--midi-load-state")) {
      printf("Loading MIDI config from flash\n");
      write_config_command(LOAD_MIDI_STATE, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-mss") || !strcmp(argv[param_count], "--midi-save-state")) {
      printf("Saving MIDI config to flash\n");
      write_config_command(SAVE_MIDI_STATE, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-mrs") || !strcmp(argv[param_count], "--midi-reset-state")) {
      printf("Resetting MIDI config to defaults and erasing its flash slots\n");
      write_config_command(RESET_MIDI_STATE, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-mui") || !strcmp(argv[param_count], "--midi-uart-in")) {
      param_count++;
      if (param_count >= argc) {
        printf("-mui requires a value: 0 or 1\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int uin = atoi(argv[param_count]);
      if (uin > 1 || uin < 0) {
        printf("%d is not a correct MIDI UART in option, use 0 or 1\n", uin);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int upin = 17;
      if ((param_count + 1 < argc) && isdigit((unsigned char)argv[param_count + 1][0])) {
        upin = atoi(argv[++param_count]);
        if (upin < 0 || upin > 29) {
          printf("%d is not a correct GPIO\n", upin);
          cfg_fail(CFG_EXIT_USAGE);
          goto exit;
        }
      }
      flush_pending_save();
      printf("MIDI UART in set to '%s' on GPIO %d, the board saves and reboots when the value changes\n", enabled[uin], upin);
      write_config_command(SET_MIDI_UART, uin, upin, 0x0, 0x0);
      break;
    }
    if (!strcmp(argv[param_count], "-sapp") || !strcmp(argv[param_count], "--set-c64-app")) {
      if (++param_count >= argc) {
        printf("Missing C64 MIDI app number!\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int app = atoi(argv[param_count]);
      if (app < 0 || app >= (int)count_of(c64_midiapps)) {
        printf("%d is not a correct C64 MIDI app option!\n", app);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      if (!require_emulator_support()) goto exit;
      printf("Set C64 MIDI app to '%s' and save config\n", c64_midiapps[app]);
      write_config_command(SET_C64_MIDIAPP, app, 0x1, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-startapp") || !strcmp(argv[param_count], "--start-c64-app")) {
      int app = -1; /* Configured app */
      if (param_count + 1 < argc && argv[param_count + 1][0] != '-') {
        char * end = NULL;
        const long n = strtol(argv[++param_count], &end, 10);
        if (end == argv[param_count] || *end != '\0' || n < 0 || n >= (long)count_of(c64_midiapps)) {
          printf("%s is not a correct C64 MIDI app option!\n", argv[param_count]);
          cfg_fail(CFG_EXIT_USAGE);
          goto exit;
        }
        app = (int)n;
      }
      if (!require_emulator_support()) goto exit;
      if (app >= 0) { /* Firmware ignores START while an app runs */
        printf("Starting C64 MIDI app '%s' without saving\n", c64_midiapps[app]);
        write_config_command(STOP_C64_MIDIAPP, 0x0, 0x0, 0x0, 0x0);
        write_config_command(SET_C64_MIDIAPP, app, 0x0, 0x0, 0x0);
      } else {
        printf("Starting C64 MIDI app\n");
      }
      write_config_command(START_C64_MIDIAPP, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-stopapp") || !strcmp(argv[param_count], "--stop-c64-app")) {
      if (!require_emulator_support()) goto exit;
      printf("Stopping C64 MIDI app\n");
      write_config_command(STOP_C64_MIDIAPP, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-restartapp") || !strcmp(argv[param_count], "--restart-c64-app")) {
      if (!require_emulator_support()) goto exit;
      printf("Restarting C64 MIDI app\n");
      write_config_command(RESTART_C64_MIDIAPP, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-wifis") || !strcmp(argv[param_count], "--wifi-status")) {
      if (!require_net_support()) goto exit;
      printf("Reading WiFi/NSD status\n");
      print_wifi_status();
      continue;
    }
    if (!strcmp(argv[param_count], "-rnc") || !strcmp(argv[param_count], "--read-net-config")) {
      if (!require_net_support()) goto exit;
      printf("Reading network config\n");
      read_net_config();
      print_net_config();
      continue;
    }
    if (!strcmp(argv[param_count], "-ssid") || !strcmp(argv[param_count], "--wifi-ssid")) {
      if (!require_wifi_support()) goto exit;
      param_count++;
      if (argv[param_count] == NULL) {
        printf("No SSID supplied\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Setting WiFi SSID\n");
      write_net_string_command(WIFI_SET_SSID, argv[param_count]);
      continue;
    }
    if (!strcmp(argv[param_count], "-psk") || !strcmp(argv[param_count], "--wifi-psk")) {
      if (!require_wifi_support()) goto exit;
      param_count++;
      if (argv[param_count] == NULL) {
        printf("No PSK supplied\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Setting WiFi PSK\n"); /* Never log or print the value itself */
      write_net_string_command(WIFI_SET_PSK, argv[param_count]);
      continue;
    }
    if (!strcmp(argv[param_count], "-host") || !strcmp(argv[param_count], "--wifi-hostname")) {
      if (!require_net_support()) goto exit;
      param_count++;
      if (argv[param_count] == NULL) {
        printf("No hostname supplied\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Setting hostname\n");
      write_net_string_command(WIFI_SET_HOSTNAME, argv[param_count]);
      continue;
    }
    if (!strcmp(argv[param_count], "-wen") || !strcmp(argv[param_count], "--wifi-enable")) {
      if (!require_wifi_support()) goto exit;
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int en = atoi(argv[param_count]);
      if (en > 1) {
        printf("%d is not an enable option!\n", en);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set WiFi to: %s\n", enabled[en]);
      write_config_command(WIFI_ENABLE, en, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-nsden") || !strcmp(argv[param_count], "--nsd-enable")) {
      if (!require_nsd_support()) goto exit;
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int en = atoi(argv[param_count]);
      if (en > 1) {
        printf("%d is not an enable option!\n", en);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set Network SID Device to: %s\n", enabled[en]);
      write_config_command(NSD_ENABLE, en, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-discen") || !strcmp(argv[param_count], "--disc-enable")) {
      if (!require_net_support()) goto exit;
      if (!board_has_nsd()) {
        printf("This firmware does not support toggling discovery, update firmware\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int en = atoi(argv[param_count]);
      if (en > 1) {
        printf("%d is not an enable option!\n", en);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set Discovery to: %s\n", enabled[en]);
      write_config_command(DISCOVERY_ENABLE, en, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-nsdp") || !strcmp(argv[param_count], "--nsd-port")) {
      if (!require_nsd_support()) goto exit;
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int port = atoi(argv[param_count]);
      if (port <= 0 || port > 0xFFFF) {
        printf("%d is not a correct port number!\n", port);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set Network SID Device port to: %d\n", port);
      write_config_command(NSD_SET_PORT, ((port >> 8) & 0xFF), (port & 0xFF), 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-unen") || !strcmp(argv[param_count], "--usbnet-enable")) {
      if (!require_usbnet_support("-unen")) goto exit;
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      if (strcmp(argv[param_count], "0") && strcmp(argv[param_count], "1")) {
        printf("%s is not an enable option, use 0 or 1\n", argv[param_count]);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int en = atoi(argv[param_count]);
      flush_pending_save();
      printf("USB network set to '%s', the board saves and reboots when the value changes\n", (en ? "On" : "Off"));
      write_config_command(SET_USBNET, en, 0x0, 0x0, 0x0);
      break;
    }
    if (!strcmp(argv[param_count], "-unipm") || !strcmp(argv[param_count], "--usbnet-ip-mode")) {
      if (!require_usbnet_support("-unipm")) goto exit;
      param_count++;
      if (argv[param_count] == NULL) {
        printf("No IP mode supplied, use dhcp, static or server\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int mode;
      if (!strcmp(argv[param_count], "dhcp") || !strcmp(argv[param_count], "0")) mode = 0;
      else if (!strcmp(argv[param_count], "static") || !strcmp(argv[param_count], "1")) mode = 1;
      else if (!strcmp(argv[param_count], "server") || !strcmp(argv[param_count], "2")) mode = 2;
      else {
        printf("%s is not an IP mode, use dhcp, static or server!\n", argv[param_count]);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set USB network IP mode to: %s (use -unapply to persist and apply)\n", usbnet_ip_modes[mode]);
      write_config_command(USBNET_IP_MODE, mode, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-unst") || !strcmp(argv[param_count], "--usbnet-static")) {
      if (!require_usbnet_support("-unst")) goto exit;
      param_count++;
      uint8_t addr[12] = { 0 };
      if (argv[param_count] == NULL || !parse_usbnet_static(argv[param_count], addr)) {
        printf("Use -unst <ip>,<netmask>[,<gateway>] with dotted quads, e.g. 192.168.65.1,255.255.255.0,192.168.65.254\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      if ((addr[0] == 0 && addr[1] == 0 && addr[2] == 0 && addr[3] == 0)
        || (addr[0] == 255 && addr[1] == 255 && addr[2] == 255 && addr[3] == 255)) {
        printf("IP address %u.%u.%u.%u is not usable!\n", addr[0], addr[1], addr[2], addr[3]);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set USB network static IP to: %u.%u.%u.%u netmask %u.%u.%u.%u gateway %u.%u.%u.%u (use -unapply to persist and apply)\n",
        addr[0], addr[1], addr[2], addr[3], addr[4], addr[5], addr[6], addr[7], addr[8], addr[9], addr[10], addr[11]);
      uint8_t buf[14] = { (uint8_t)((COMMAND << 6) | CONFIG), USBNET_SET_STATIC };
      memcpy(&buf[2], addr, 12);
      write_chars(buf, count_of(buf));
      continue;
    }
    if (!strcmp(argv[param_count], "-unipc") || !strcmp(argv[param_count], "--usbnet-ipcfg")) {
      if (!require_usbnet_support("-unipc")) goto exit;
      print_usbnet_ipcfg();
      continue;
    }
    if (!strcmp(argv[param_count], "-wapply") || !strcmp(argv[param_count], "--wifi-apply")) {
      if (!require_net_support()) goto exit;
      printf("Persisting and applying network config\n");
      write_config_command(WIFI_APPLY, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-wforget") || !strcmp(argv[param_count], "--wifi-forget")) {
      if (!require_net_support()) goto exit;
      printf("Erasing stored WiFi credentials\n");
      write_config_command(WIFI_FORGET, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-unapply") || !strcmp(argv[param_count], "--usbnet-apply")) {
      if (!require_usbnet_support("-unapply")) goto exit;
      printf("Persisting and applying network config\n");
      write_config_command(WIFI_APPLY, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-unforget") || !strcmp(argv[param_count], "--usbnet-forget")) {
      if (!require_usbnet_support("-unforget")) goto exit;
      printf("Resetting network config to defaults\n");
      write_config_command(WIFI_FORGET, 0x0, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-bten") || !strcmp(argv[param_count], "--bt-nsd-enable")) {
      if (!require_wifi_support()) goto exit;
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int en = atoi(argv[param_count]);
      if (en > 1) {
        printf("%d is not an enable option!\n", en);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Set Bluetooth Network SID Device to: %s\n", enabled[en]);
      write_config_command(BT_NSD_ENABLE, en, 0x0, 0x0, 0x0);
      continue;
    }

    if (!strcmp(argv[param_count], "-sad") || !strcmp(argv[param_count], "--sock-autodetect")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int det = atoi(argv[param_count]);
      if(det > 1) {
        printf("%d is not a correct socket autodetect option!\n", det);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Disable automatic socket change detection on boot set to '%s'\n", enabled[det]);
      write_config_command(SOCKET_DETECT, det, 0x0, 0x0, 0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-pad") || !strcmp(argv[param_count], "--preset-detect")) {
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int det = atoi(argv[param_count]);
      if(det > 1) {
        printf("%d is not a correct preset autodetect option!\n", det);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("Disable silent automatic detection on preset select set to '%s'\n", enabled[det]);
      write_config_command(PRESET_DETECT, det, det, 0x0, 0x0);  /* Send value in both bytes, firmware reads buffer[2] */
      continue;
    }
    if (!strcmp(argv[param_count], "-lclk") || !strcmp(argv[param_count], "--link-clock")) {
      param_count++;
      if (param_count >= argc) {
        printf("-lclk requires a value: 0 or 1\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int lnk = atoi(argv[param_count]);
      if (lnk > 1 || lnk < 0) {
        printf("%d is not a correct clock link option, use 0 or 1\n", lnk);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      flush_pending_save();
      printf("Clock link set to '%s', the board saves and reboots when the value changes\n", enabled[lnk]);
      write_config_command(LINK_CLOCK, lnk, 0x0, 0x0, 0x0);
      break;
    }
    if (!strcmp(argv[param_count], "-rxring") || !strcmp(argv[param_count], "--rx-ring")) {
      if (!fw_has_rxring()) {
        printf("USB RX ringbuffer needs firmware newer than v0.8.1\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      param_count++;
      if (param_count >= argc) {
        printf("-rxring requires a value: 0 or 1\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      int rx = atoi(argv[param_count]);
      if (rx > 1 || rx < 0) {
        printf("%d is not a correct USB RX ringbuffer option, use 0 or 1\n", rx);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      flush_pending_save();
      printf("USB RX ringbuffer set to '%s', the board saves and reboots when the value changes\n", (rx ? "On" : "Off"));
      write_config_command(SET_RX_RING, rx, 0x0, 0x0, 0x0);
      break;
    }
    if ((!strcmp(argv[param_count], "-inband") || !strcmp(argv[param_count], "--in-band"))
        && !has_arg(full_argc, argv, "-w", "--write-config")) {  /* '-w' handles its own */
      if (!fw_has_inband()) {
        printf("In-band config mode needs firmware v0.9.1 or newer\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      param_count++;
      if (value_missing(argv, param_count)) goto exit;
      int ib = atoi(argv[param_count]);
      if (ib > 1 || ib < 0) {
        printf("%d is not a correct in-band config option, use 0 or 1\n", ib);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      printf("In-band config mode set to '%s'\n", (ib ? "On" : "Off"));
      write_config_command(SET_INBAND, ib, 0x0, 0x0, 0x0);  /* Save byte 0, '-s' saves */
      continue;
    }
    int size = 0;
    if (!strcmp(argv[param_count], "-configr")) {
      param_count++;  /* skip usbsid executable and -config self */
      if (argv[param_count] == NULL || argv[param_count + 1] == NULL) {
        printf("-configr requires N followed by -config\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      size = atoi(argv[param_count++]);
      printf("size %d\n", size);
      argc-=2;
      /* break; */
    }
    if (!strcmp(argv[param_count], "-config") || !strcmp(argv[param_count], "--config-command")) {
      printf("-config requires 5 additional config commands and cannot run with any other option!\n");
      if (argc < 6) printf("You supplied %d command line arguments\n", argc);
      param_count++;  /* skip usbsid executable and -config self */
      uint8_t cmd = 0, a = 0, b = 0, c = 0, d = 0;
      if (argc <= 2) {
        printf("Unable to continue without required arguments, exiting...\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      if (argc > 8) {
        if (argc > MAX_BUFFER_SIZE) {  /* Fit 2 header bytes and the values in one frame */
          printf("-config takes at most %d values, got %d, nothing sent\n",
            MAX_BUFFER_SIZE - 2, argc - 2);
          cfg_fail(CFG_EXIT_USAGE);
          goto exit;  /* Drop the deferred save */
        }
        uint8_t test_buffer[MAX_BUFFER_SIZE] = {0};
        test_buffer[0] = ((COMMAND << 6) | CONFIG);
        test_buffer[1] = WRITE_CONFIG;
        int tb_count = 2;
        for (int i = 2; i < argc; i++) {
          test_buffer[tb_count++] = strtol(argv[i], NULL, 16);
        }
        print_cfg_buffer(test_buffer, MAX_BUFFER_SIZE);
        write_chars(test_buffer, MAX_BUFFER_SIZE);
        break;
      }
      const int wanted = (argc >= 7) ? 5 : argc - 2;  /* Values read below */
      for (int i = 0; i < wanted; i++) {
        if (argv[param_count + i] == NULL) {
          printf("Unable to continue without required arguments, exiting...\n");
          cfg_fail(CFG_EXIT_USAGE);
          goto exit;
        }
      }
      if (argc >= 3)  cmd = strtol(argv[param_count++], NULL, 16);
      if (argc >= 4)  a = strtol(argv[param_count++], NULL, 16);
      if (argc >= 5)  b = strtol(argv[param_count++], NULL, 16);
      if (argc >= 6)  c = strtol(argv[param_count++], NULL, 16);
      if (argc >= 7)  d = strtol(argv[param_count++], NULL, 16);
      printf("Sending: 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x\n", cmd, a, b, c, d);
      write_config_command(cmd, a, b, c, d);
      if (size != 0) {
        int len;
        memset(read_data, 0, count_of(read_data));
        len = read_chars(read_data, size);
        printf("[R %u] %02X\n", len, read_data[0]);
        if (size > 1) {
          print_cfg_buffer(read_data, size);
        }
      }
      break;
    }
    if (!strcmp(argv[param_count], "-mute")) {
      printf("Muting all SID's\n");
      uint8_t buf[5] = { ((COMMAND << 6) | MUTE), 1, 0, 0, 0 };
      write_chars(buf, count_of(buf));
      continue;
    }
    if (!strcmp(argv[param_count], "-unmute")) {
      printf("Unmuting all SID's\n");
      uint8_t buf[5] = { ((COMMAND << 6) | UNMUTE), 1, 0, 0, 0 };
      write_chars(buf, count_of(buf));
      continue;
    }
    if (!strcmp(argv[param_count], "-command")) {
      param_count++;  /* skip usbsid executable and -command self */
      const int argcnt = (full_argc - param_count);  /* Values after -command */
      const uint8_t cmd = (argcnt > 0) ? strtol(argv[param_count], NULL, 16) : 0;
      if (argcnt <= 0 || argcnt < command_min_args(cmd)) {
        printf("Unable to continue without required arguments, exiting...\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      if (argcnt > MAX_BUFFER_SIZE) {  /* Fit the frame in one USB packet */
        printf("-command takes at most %d values, command byte included, got %d, nothing sent\n",
          MAX_BUFFER_SIZE, argcnt);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;  /* Drop the deferred save */
      }
      printf("Got %d args, commands: ", argc);
      uint8_t buf[argcnt];
      for (int i = 0; i < argcnt; i++) {
        buf[i] = strtol(argv[param_count++], NULL, 16);
        printf("%02x ", buf[i]);
      }
      printf("\n");

      if (((cmd & 0xF0) == 0x40) && ((cmd & 0x0F) > 0)) {
        printf("Reading registers: ");
        for (int i = 1; i < count_of(buf); i++) {
          printf("$%02x ", buf[i]);
        }
        printf("\n");
        write_chars(buf, count_of(buf));
        int len;
        memset(read_data_max, 0, count_of(read_data_max));
        const int regs = (argcnt - 1 < (int)count_of(read_data_max)) ? argcnt - 1 : (int)count_of(read_data_max);
        len = read_chars(read_data_max, regs);
        printf("Result (%d): ", len);
        for (int i = 0; i < len && i < regs; i++) {
          printf("$%02x:%02x  ", buf[i+1], read_data_max[i]);
        }
        printf("\n");
      }
      else if (cmd <= 0xF0) {
        printf("Sending:");
        for (int i = 0; i < argcnt; i++) {
          printf(" 0x%02x", buf[i]);
        }
        printf("\n");
        // uint8_t buf[5] = { cmd, cmdargs[0], cmdargs[1], cmdargs[2], cmdargs[3] };
        write_chars(buf, count_of(buf));
        if ((cmd & 0xF0) == 0x40 || cmd == 0xC4) {
          int len;
          memset(read_data, 0, count_of(read_data));
          len = read_chars(read_data, count_of(read_data));
          printf("[R %u] %02X\n", len, read_data[0]);
        }
      } /* else if (cmd == 0xF0) {
        printf("Sending: 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x\n", cmd, a, b, c, d);
        uint8_t buf[5] = { cmd, a, b, c, d };
        write_chars(buf, count_of(buf));
        if ((cmd & 0xF0) == 0x40 || cmd == 0xC4) {
          int len;
          memset(read_data, 0, count_of(read_data));
          len = read_chars(read_data, count_of(read_data));
          printf("[R %u] %02X\n", len, read_data[0]);
        }
      } */
      else if (cmd == 0xFF) {
        uint8_t frame[5] = { buf[1], buf[2], buf[3], buf[4], buf[5] };
        printf("Sending: 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x\n",
          frame[0], frame[1], frame[2], frame[3], frame[4]);
        for (int i = 0; i < 50; i++)
          write_chars(frame, count_of(frame));
      }
      else if (cmd == 0xFE) {
        printf("Sending: 0x%02x: 0x%02x (0x%02x & 0x%02x) * 31\n", 0x80, buf[1], buf[2], buf[3]);
        uint8_t temp1[2] = {buf[1], buf[2]};
        uint8_t temp2[2] = {buf[1], buf[3]};
        uint8_t mbuf[63];
        mbuf[0] = (0x0 | 63);
        printf("[BUFFER] ");
        for (int i = 1; i + 1 < (int)count_of(mbuf); i+=2) {
          memcpy(mbuf+i, ((i % 4) == 1) ? temp1 : temp2, 2);  /* Alternate the pairs */
          printf("$%02X:$%02X ", mbuf[i], mbuf[i+1]);
        }
        printf("\n");
        write_chars(mbuf, count_of(mbuf));
      }
      else {
        printf("Command 0x%02x is not supported, nothing sent\n", cmd);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;  /* Drop the deferred save */
      }

      break;
    }
    if (!strcmp(argv[param_count], "-dsid") || !strcmp(argv[param_count], "--detect-sid-types")) {
      uint8_t detection_routine = 255;
      if (argv[param_count+1] != NULL && !startsWith(argv[param_count+1], "-")) {
        detection_routine = strtol(argv[++param_count], NULL, 10);
      }
      uint8_t address = 255;
      if (argv[param_count+1] != NULL && !startsWith(argv[param_count+1], "-")) {
        address = strtol(argv[++param_count], NULL, 16);
      } else { address = 0x00; }
      if (detection_routine == 255) {
        printf("Sending autodetect SID's command to USBSID-Pico and reading config\n");
        sid_autodetect(detection_routine,0x00);
      } else {
        printf("Sending autodetect SID's command with routine '%d' @ $%02x to USBSID-Pico and reading config\n",
          detection_routine, address);
        sid_autodetect(detection_routine,address);
      }
      printf("Printing config\n");
      print_config();
      continue;
    }
    if (!strcmp(argv[param_count], "-dclone") || !strcmp(argv[param_count], "--detect-clone-types")) {
      printf("Sending autodetect clone command to USBSID-Pico and reading config\n");
      clone_autodetect();
      printf("Printing config\n");
      print_config();
      continue;
    }
    if (cfg_clone_is_opt(argv[param_count])) {
      int clone_rc = cfg_clone_opt(us, argc, argv, &param_count);
      if (clone_rc != CFG_CLONE_EXIT_OK) {
        cfg_fail(clone_rc);
        goto exit;  /* Skip later options and the deferred '-s' */
      }
      continue;
    }
    if (!strcmp(argv[param_count], "-auto") || !strcmp(argv[param_count], "--auto-detect-all")) {
      bool reboot = ((argv[param_count+1] != NULL) && !startsWith(argv[param_count+1], "-")) ? atoi(argv[++param_count]) : 1;
      if (reboot) flush_pending_save();
      printf("Sending start autodetection and reboot command to USBSID-Pico (%s)\n", (reboot?"with reboot":"without reboot"));
      run_autodetection(reboot);
      if (reboot) {
        if (usid_dev != -1 || usid_dev == 0) {
          usbsid_close();
        }
        printf("Waiting 5 seconds for USBSID-Pico to reboot...\n");
        sleep(5);
        if (usbsid_init() != 0) {
          cfg_fail(CFG_EXIT_FAIL);
          goto exit;
        }
        read_config();
      }
      printf("Printing config\n");
      print_config();
      continue;
    }

    if (!strcmp(argv[param_count], "-w") || !strcmp(argv[param_count], "--write-config")) {
      printf("Reading config\n");
      read_config();
      bool fmopl_pending = false;  /* '-fm 1', sent after all other settings */
      for (int pc = 1; pc < argc; pc++) {

        if (!strcmp(argv[pc], "-c") || !strcmp(argv[pc], "--sid-clock")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int clockrate = atoi(argv[pc]);
          if(clockrate >= count_of(clockrates)) {
            printf("%d is not a correct clockrate option!\n", clockrate);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set SID clockrate from %d to: %d\n", usbsid_config.clock_rate, clockrates[clockrate]);
          usbsid_config.clock_rate = clockrates[clockrate];

          for (int pcl = 1; pcl < argc; pcl++) {
            if (!strcmp(argv[pcl], "-l") || !strcmp(argv[pcl], "--lockclockrate")) {
              pcl++;
              if (value_missing(argv, pcl)) goto exit;
              int lock = atoi(argv[pcl]);
              if(lock < 0 || lock > 1) {
                printf("%d is not a correct lock clockrate option!\n", lock);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              usbsid_config.lock_clockrate = lock;
            }
          }
          write_config_command(SET_CONFIG, 0x0, clockspeed_n(usbsid_config.clock_rate), usbsid_config.lock_clockrate, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-au") || !strcmp(argv[pc], "--audio-switch")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int sw = atoi(argv[pc]);
          printf("Set mono/stereo audio switch from '%s' to '%s'\n", mono_stereo[usbsid_config.stereo_en], mono_stereo[sw]);
          write_config_command(SET_CONFIG, 0xA, sw, 0x0, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-la") || !strcmp(argv[pc], "--lockaudio")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int sw = atoi(argv[pc]);
          printf("Set lock mono/stereo audio switch from '%s' to '%s'\n", truefalse[usbsid_config.lock_audio_sw], truefalse[sw]);
          write_config_command(SET_CONFIG, 0xB, sw, 0x0, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-rxring") || !strcmp(argv[pc], "--rx-ring")) {
          if (!fw_has_rxring()) {
            printf("USB RX ringbuffer needs firmware newer than v0.8.1\n");
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          pc++;
          int rx = (pc < argc) ? atoi(argv[pc]) : -1;
          if (rx < 0 || rx > 1) {
            printf("USB RX ringbuffer option must be 0 or 1\n");
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set USB RX ringbuffer from %s to: %s (applies after save and reboot)\n", enabled[usbsid_config.rx_ring], enabled[rx]);
          usbsid_config.rx_ring = rx;
          write_config_command(SET_CONFIG, BOARD_RXRING, rx, 0x0, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-inband") || !strcmp(argv[pc], "--in-band")) {
          if (!fw_has_inband()) {
            printf("In-band config mode needs firmware v0.9.1 or newer\n");
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int ib = atoi(argv[pc]);
          if (ib < 0 || ib > 1) {
            printf("In-band config option must be 0 or 1\n");
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set in-band config mode from %s to: %s\n", enabled[usbsid_config.inband], enabled[ib]);
          usbsid_config.inband = ib;
          write_config_command(SET_CONFIG, BOARD_INBAND, ib, 0x0, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-fm") || !strcmp(argv[pc], "--fmopl-enabled")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int en = atoi(argv[pc]);
          if(en < 0 || en >= count_of(enabled)) {
            printf("%d is not an enable option!\n", en);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set FMOpl from %s to: %s\n", enabled[usbsid_config.FMOpl.enabled], enabled[en]);
          usbsid_config.FMOpl.enabled = en;
          fmopl_pending = (en == 1);
          if (en == 0) write_config_command(SET_CONFIG, BOARD_FMOPL, 0x0, 0x0, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-led") || !strcmp(argv[pc], "--led-enabled")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int en = atoi(argv[pc]);
          if(en >= count_of(enabled)) {
            printf("%d is not an enable option!\n", en);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set LED from %s to: %s\n", enabled[usbsid_config.LED.enabled], enabled[en]);
          usbsid_config.LED.enabled = en;
          write_config_command(SET_CONFIG, 0x3, 0x0, en, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-lbr") || !strcmp(argv[pc], "--led-breathe")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int en = atoi(argv[pc]);
          if(en >= count_of(enabled)) {
            printf("%d is not an enable option!\n", en);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set LED idle breathing from %s to: %s\n", enabled[usbsid_config.LED.idle_breathe], enabled[en]);
          usbsid_config.LED.idle_breathe = en;
          write_config_command(SET_CONFIG, 0x3, 0x1, en, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-rgb") || !strcmp(argv[pc], "--rgb-enabled")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int en = atoi(argv[pc]);
          if(en >= count_of(enabled)) {
            printf("%d is not an enable option!\n", en);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set RGBLED from %s to: %s\n", enabled[usbsid_config.RGBLED.enabled], enabled[en]);
          usbsid_config.RGBLED.enabled = en;
          write_config_command(SET_CONFIG, 0x4, 0x0, en, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-rgbbr") || !strcmp(argv[pc], "--rgb-breathe")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int en = atoi(argv[pc]);
          if(en >= count_of(enabled)) {
            printf("%d is not an enable option!\n", en);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set RGBLED idle breathing from %s to: %s\n", enabled[usbsid_config.RGBLED.idle_breathe], enabled[en]);
          usbsid_config.RGBLED.idle_breathe = en;
          write_config_command(SET_CONFIG, 0x4, 0x1, en, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-br") || !strcmp(argv[pc], "--rgb-brightness")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int brightness = atoi(argv[pc]);
          if(brightness < 0 || brightness > 255) {
            printf("%d is not a correct brightness value!\n", brightness);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set RGBLED brightness from %d to: %d\n", usbsid_config.RGBLED.brightness, brightness);
          usbsid_config.RGBLED.brightness = brightness;
          write_config_command(SET_CONFIG, 0x4, 0x2, brightness, 0x0);
          continue;
        }
        if (!strcmp(argv[pc], "-rgbsid") || !strcmp(argv[pc], "--rgb-sidtouse")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int sid = atoi(argv[pc]);
          if(sid == 0 || sid > 4) {
            printf("%d is not a correct SID number!\n", sid);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          printf("Set RGBLED SID to use from %d to: %d\n", usbsid_config.RGBLED.sid_to_use, sid);
          usbsid_config.RGBLED.sid_to_use = sid;
          write_config_command(SET_CONFIG, 0x4, 0x3, sid, 0x0);
          continue;
        }

        if (!strcmp(argv[pc], "-sock") || !strcmp(argv[pc], "--socket")) {
          pc++;
          if (value_missing(argv, pc)) goto exit;
          int socket = socket_number(argv[pc]);
          if (socket == 0) {
            printf("Incorrect socket number: %s\n", argv[pc]);
            cfg_fail(CFG_EXIT_USAGE);
            goto exit;
          }
          char * str = (socket == 1 ? "One" : "Two");
          Socket * socket_pointer = (socket == 1 ? &usbsid_config.socketOne : &usbsid_config.socketTwo);
          for (int p = 1; p < argc; p++) {

            if (!strcmp(argv[p], "-test") || !strcmp(argv[p], "--test")) {
              printf("%d ?\n", socket_pointer->enabled);
              printf("%d ?\n", socket_pointer->dualsid);
              printf("%d ?\n", socket_pointer->chiptype);
              printf("%d ?\n", socket_pointer->sid1.type);
              printf("%d ?\n", socket_pointer->sid2.type);
              if (socket == 2) printf("%d ?\n", usbsid_config.mirrored);
              goto exit;
            }

            if (socket == 2 && (!strcmp(argv[p], "-a1") || !strcmp(argv[p], "--as-one"))) {
              p++;
              if (argv[p] == NULL) {
                printf ("No argument supplied for option '%s'\n", argv[--p]);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              int asone = atoi(argv[p]);
              if (asone >= count_of(enabled)) {
                printf("%d is not an enable option!\n", asone);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              printf("Set SocketTwo act-as-one from %s to: %s\n", enabled[usbsid_config.mirrored], enabled[asone]);
              usbsid_config.mirrored = asone;
              write_config_command(SET_CONFIG, 0x2, 0x6, usbsid_config.mirrored, 0);
              continue;
            }

            if (!strcmp(argv[p], "-en") || !strcmp(argv[p], "--enabled")) {
              p++;
              if (argv[p] == NULL) {
                printf ("No argument supplied for option '%s'\n", argv[--p]);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              int en = atoi(argv[p]);
              if (en >= count_of(enabled)) {
                printf("%d is not an enable option!\n", en);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              printf("Set Socket%s enabled from %s to: %s\n", str, enabled[socket_pointer->enabled], enabled[en]);
              socket_pointer->enabled = en;
              write_config_command(SET_CONFIG, socket, 0x0, socket_pointer->enabled, 0);
              continue;
            }

            if (!strcmp(argv[p], "-ds") || !strcmp(argv[p], "--dualsid")) {
              p++;
              if (argv[p] == NULL) {
                printf ("No argument supplied for option '%s'\n", argv[--p]);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              int en = atoi(argv[p]);
              if (en >= count_of(enabled)) {
                printf("%d is not an dualsid option!\n", en);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              printf("Set Socket%s dualsid from %s to: %s\n", str, enabled[socket_pointer->dualsid], enabled[en]);
              socket_pointer->dualsid = en;
              write_config_command(SET_CONFIG, socket, 0x1, socket_pointer->dualsid, 0x0);
              continue;
            }

            if (!strcmp(argv[p], "-chip") || !strcmp(argv[p], "--chiptype")) {
              p++;
              if (argv[p] == NULL) {
                printf ("No argument supplied for option '%s'\n", argv[--p]);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              int t = atoi(argv[p]);
              if (t >= count_of(chiptypes)) {
                printf("%d is not an chiptype option!\n", t);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              printf("Set Socket%s chiptype from %s to: %s\n", str, chiptypes[socket_pointer->chiptype], chiptypes[t]);
              socket_pointer->chiptype = t;
              write_config_command(SET_CONFIG, socket, 0x2, socket_pointer->chiptype, 0x0);
              continue;
            }
            if (!strcmp(argv[p], "-sid1") || !strcmp(argv[p], "--sid1type")) {
              p++;
              if (argv[p] == NULL) {
                printf ("No argument supplied for option '%s'\n", argv[--p]);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              int t = atoi(argv[p]);
              if (t >= count_of(sidtypes)) {
                printf("%d is not an sid1type option!\n", t);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              printf("Set Socket%s sid1type from %s to: %s\n", str, sidtypes[socket_pointer->sid1.type], sidtypes[t]);
              socket_pointer->sid1.type = t;
              write_config_command(SET_CONFIG, socket, 0x4, socket_pointer->sid1.type, 0x0);
              continue;
            }

            if (!strcmp(argv[p], "-sid2") || !strcmp(argv[p], "--sid2type")) {
              p++;
              if (argv[p] == NULL) {
                printf ("No argument supplied for option '%s'\n", argv[--p]);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              int t = atoi(argv[p]);
              if (t >= count_of(sidtypes)) {
                printf("%d is not an sid2type option!\n", t);
                cfg_fail(CFG_EXIT_USAGE);
                goto exit;
              }
              printf("Set Socket%s sid2type from %s to: %s\n", str, sidtypes[socket_pointer->sid2.type], sidtypes[t]);
              socket_pointer->sid2.type = t;
              write_config_command(SET_CONFIG, socket, 0x5, socket_pointer->sid2.type, 0x0);
              continue;
            }
          }
        }
      }
      if (fmopl_pending) enable_board_fmopl();
      continue;
    }

    if (!strcmp(argv[param_count], "-import") || !strcmp(argv[param_count], "--import-config")) {
      param_count++;
      char * filename = argv[param_count];
      if (filename == NULL) {
        printf("No filename supplied\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      const size_t len = strlen(filename);
      const char *last_four = (len >= 4) ? &filename[len-4] : filename;
      if ((strcmp(last_four,  ".ini"))) {
        printf("Incorrect file extension: '%s'\n", last_four);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      FILE *f = fopen(filename, "rb");
      if (f == NULL) {
        printf("Error reading config file: %s\n", filename);
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      } else {
       fclose(f);
      }
      printf("Reading config from file %s\n", filename);
      ini_refused = false;
      const int ini_error = ini_parse(filename, import_ini, &usbsid_config);
      if (ini_error != 0) {
        printf("Error in config file %s (line %d)\n", filename, ini_error);
        ini_refused = true;
      }
      /* Check whole config before the first send, report every problem */
      if (!fmopl_config_valid(&usbsid_config)) ini_refused = true;
      if (ini_refused) {
        printf("Import refused, nothing sent to the board\n");
        cfg_fail(CFG_EXIT_USAGE);
        goto exit;
      }
      print_config();
      printf("Writing config to USBSID-Pico\n");
      write_config(&usbsid_config);
      /* printf("Sending save config command\n"); */
      /* save_config(0); */ /* Disabled, already done in write_config() */
      printf("Reading back config from USBSID-Pico for visual verification\n");
      read_config();
      print_config();
      goto exit;
    }
    if (!strcmp(argv[param_count], "-export") || !strcmp(argv[param_count], "--export-config")) {
      param_count++;
      char * filename = argv[param_count];
      if (filename == NULL || filename == 0x0) {
        filename = "USBSID-Pico-cfg.ini";
      }
      const size_t len = strlen(filename);
      const char *last_four = (len >= 4) ? &filename[len-4] : filename;
      if ((strcmp(last_four,  ".ini"))) {
        printf("Incorrect file extension: '%s', using default filename\n", last_four);
        filename = "USBSID-Pico-cfg.ini";
      }
      printf("Reading USBSID-Pico firmware version\n");
      read_version(USBSID_VERSION, 0);
      // printf("Reading USBSID-Pico PCB version\n");
      // read_version(US_PCB_VERSION, 0); // TODO: Needs ini file implementation
      printf("Reading config from USBSID-Pico\n");
      read_config();
      print_config();
      printf("Writing config to new ini file\n");
      write_config_ini(&usbsid_config, filename);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-default") || !strcmp(argv[param_count], "--default-ini")) {
      printf("Generating default config\n");
      write_config_ini(&usbsid_config, "USBSID-Pico-cfg.ini");
      goto exit;
    }
    if (!strcmp(argv[param_count], "-a") || !strcmp(argv[param_count], "--apply-config")) {
      printf("Sending apply config command\n");
      apply_config();
      continue;
    }
    if (!strcmp(argv[param_count], "-s") || !strcmp(argv[param_count], "--save-config")) {
      pending_save = true;
      continue;
    }
    if (!strcmp(argv[param_count], "-sr") || !strcmp(argv[param_count], "--save-reboot")) {
      pending_save = false; /* The save and reboot command saves as well */
      printf("Sending save config and reboot command\n");
      save_config(1);
      continue;
    }
    if (!strcmp(argv[param_count], "-rl") || !strcmp(argv[param_count], "--reload-config")) {
      printf("Sending reload config from flash command\n");
      write_config_command(RELOAD_CONFIG,0x0,0x0,0x0,0x0);
      continue;
    }
    if (!strcmp(argv[param_count], "-reset") || !strcmp(argv[param_count], "--reset-sids")) {
      printf("Sending reset command\n");
      write_command(RESET_SID);
      continue;
    }
    if (!strcmp(argv[param_count], "--reset-sid-registers")) {
      printf("Sending reset registers command\n");
      command_buffer[1] = 1;
      write_command(RESET_SID);
      continue;
    }
    if (!strcmp(argv[param_count], "-reboot") || !strcmp(argv[param_count], "--reboot-usp")) {
      flush_pending_save();
      printf("Sending reboot command\n");
      write_command(RESET_MCU);
      goto exit;
    }
    if (!strcmp(argv[param_count], "-boot") || !strcmp(argv[param_count], "--bootloader")) {
      flush_pending_save();
      printf("Sending reboot to bootloader command\n");
      write_command(BOOTLOADER);
      goto exit;
    }
    check_unhandled(full_argc, argv, argv[param_count]);
  }
  flush_pending_save();
exit:;
};


/* ---------------------- */

int main(int argc, char **argv)
{
  memset(version, 0, MAX_BUFFER_SIZE);
  memset(project_version, 0, MAX_BUFFER_SIZE);
  memset(config, 0, FLASH_PAGE_SIZE);
  memset(socket_config, 0, SOCKET_BUFFER_SIZE);
  memset(read_data, 0, 1);
  memset(read_data_max, 0, MAX_BUFFER_SIZE);
  memset(read_data_uber, 0, (MAX_BUFFER_SIZE * 2));

  /* Board selection, removed from argv to keep it out of the option parsers */
  const char *board = NULL;
  if (take_board_arg(&argc, argv, &board) < 0) {
    fprintf(stderr, "-b/--board requires a value: -b=ID or --board=SERIAL\n");
    return CFG_EXIT_USAGE;
  }

  /* USBSID-Pico */
  if (argc <= 1) {
    printf("Please supply atleast 1 option\n");
    print_help(NULL);
    cfg_fail(CFG_EXIT_USAGE);
    goto exit;
  }
  if (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help") || !strcmp(argv[1], "-") || !strcmp(argv[1], "--")) {
    print_help(argv[2]);
    goto exit;
  }
  /* SIDKICK-pico */
  if (!strcmp(argv[1], "-skpico") && (argc <= 2 || !strcmp(argv[2], "-h") || !strcmp(argv[2], "--help") || !strcmp(argv[2], "-") || !strcmp(argv[2], "--"))) {
    print_help_skpico();
    if (argc <= 2) cfg_fail(CFG_EXIT_USAGE);
    goto exit;
  }
  /* Clone options that send nothing (--clone-keys, dry runs) run without a board */
  if (cfg_clone_offline(argc, argv, &cfg_exit_code)) goto exit;

  /* USBSID-Pico */
  fprintf(stdout, "Detecting USBSID-Pico boards\n");

  if (!strcmp(argv[1], "-lb") || !strcmp(argv[1], "--list-boards")) {
    if (usbsid_enumerate_boards(true, NULL) != 0) cfg_fail(CFG_EXIT_FAIL);
    goto exit;
  }

  /* First board without -b, else the requested index or serial */
  if (usbsid_enumerate_boards(false, board) != 0) {
    return CFG_EXIT_FAIL;
  }

  if (usid_dev != 0) {
    rc = usbsid_init();
    if (rc != 0) {
        return CFG_EXIT_FAIL;
    }
    char serial[USBSID_SERIAL_LEN] = {0};
    if (getserial_USBSID(us, serial, sizeof serial) > 0)
      printf("Connected to USBSID-Pico board %d (serial %s)\n", target_index, serial);
    else
      printf("Connected to USBSID-Pico board %d\n", target_index);
  }

  if (!strcmp(argv[1], "-skpico") || !strcmp(argv[1], "--sidkickpico")) {
    config_skpico(argc, argv);
    goto exit;
  } else {
    config_usbsidpico(argc, argv);
    goto exit;
  }

exit:;
  if (usid_dev != -1 || usid_dev == 0) {
    usbsid_close();
  }
  return cfg_exit_code;
};

#pragma GCC diagnostic pop
