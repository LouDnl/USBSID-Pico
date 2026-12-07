/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * cfg_clone.c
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <signal.h>
#include "cfg_clone.h"
#include "cfg_clone_bus.h"
#include "cfg_clone_chips.h"

/* SIDEmu variant numbers, 6581 and 8580 share 5..7 for the custom models */
#define VARIANT_CUSTOM1  5
#define FS_SWAP_MIN_REV_CLI 7  /* FPGASID revision with the SID 2 swap mode */

static const char * const status_texts[] = {
  "OK",                                                           /* CLONE_OK */
  "invalid argument (socket, SID, type or variant)",              /* CLONE_ERR_ARGS */
  "not a clone: the socket holds a real, unknown or unsupported chip", /* CLONE_ERR_NOT_CLONE */
  "the chip cannot do this type, SID, variant or action",         /* CLONE_ERR_UNSUPPORTED */
  "live probe found another chip than configured",                /* CLONE_ERR_PROBE_MISMATCH */
  "chip readback differs, the previous type was restored",        /* CLONE_ERR_VERIFY */
  "chip sequence or config flash readback failed",                /* CLONE_ERR_IO */
  "board is busy: config awaits -ack, SID tests, reset or pause, or a heavy operation runs, retry later", /* CLONE_ERR_BUSY */
  "socket or SID slot is disabled or absent",                     /* CLONE_ERR_NO_SOCKET */
};

static const char * const chip_names[] = {
  "MOS", "Unknown", "SKPico", "ARMSID", "ARM2SID",
  "FPGASID", "RedipSID", "PDSID", "BackSID", "SIDEmu",
  "TESID"
};

static const char * const persist_texts[] = {
  "volatile (reverts on power cycle)",
  "auto (the chip stores at once, board config saved with it)",
  "explicit (volatile until --clone-sync runs the chip save)",
};

/* Capability flag names in bit order */
static const struct { uint8_t bit; const char *name; } flag_names[] = {
  { CLONE_CAPF_SID_OK,      "SID_OK" },
  { CLONE_CAPF_FM_PER_SID,  "FM_PER_SID" },
  { CLONE_CAPF_FM_NOVERIFY, "FM_NOVERIFY" },
  { CLONE_CAPF_SET_TYPE,    "SET_TYPE" },
  { CLONE_CAPF_READ_TYPE,   "READ_TYPE" },
  { CLONE_CAPF_SAVE,        "SAVE" },
  { CLONE_CAPF_RAW,         "RAW" },
  { CLONE_CAPF_SKPICO_U64,  "SKPICO_U64" },
};

#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/**
 * @brief: Append formatted text to buf at *pos, count the full length.
 *
 */
static void put(char *buf, size_t len, int *pos, const char *fmt, ...)
{
  va_list ap;
  int n;
  va_start(ap, fmt);
  if (buf != NULL && (size_t)*pos < len) {
    n = vsnprintf(buf + *pos, len - (size_t)*pos, fmt, ap);
  } else {
    n = vsnprintf(NULL, 0, fmt, ap);
  }
  va_end(ap);
  if (n > 0) *pos += n;
}

/**
 * @brief: Compare two strings ignoring ASCII case.
 *
 */
static int str_ieq(const char *a, const char *b)
{
  for (; *a && *b; a++, b++) {
    char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
    char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
    if (ca != cb) return 0;
  }
  return *a == *b;
}

/**
 * @brief: Parse a whole string as an integer, base 0 (decimal or 0x hex).
 *
 */
static int parse_int(const char *str, long *out)
{
  char *end = NULL;
  long v;
  if (str == NULL || *str == '\0') return -1;
  v = strtol(str, &end, 0);
  if (end == str || *end != '\0') return -1;
  *out = v;
  return 0;
}

const char * cfg_clone_status_text(uint8_t status)
{
  if (status < ARRAY_LEN(status_texts)) return status_texts[status];
  return "unknown status";
}

const char * cfg_clone_chip_name(uint8_t chip)
{
  if (chip < ARRAY_LEN(chip_names)) return chip_names[chip];
  return "unknown chip";
}

const char * cfg_clone_type_name(uint8_t type)
{
  switch (type) {
    case CFG_CLONE_TYPE_8580:  return "8580";
    case CFG_CLONE_TYPE_6581:  return "6581";
    case CFG_CLONE_TYPE_FMOPL: return "FMOpl";
    default: return "unknown type";
  }
}

const char * cfg_clone_variant_name(uint8_t chip, uint8_t type, uint8_t variant)
{
  static const char * const sidemu_6581[] = { "r2", "r3", "r4", "r4ar" };
  static const char * const custom[] = { "custom1", "custom2", "custom3" };
  if (variant == 0) return "default";
  if (chip == CHIP_SIDEMU) {
    if (variant >= VARIANT_CUSTOM1 && variant < VARIANT_CUSTOM1 + 3 &&
        (type == CFG_CLONE_TYPE_6581 || type == CFG_CLONE_TYPE_8580))
      return custom[variant - VARIANT_CUSTOM1];
    if (type == CFG_CLONE_TYPE_6581 && variant <= 4) return sidemu_6581[variant - 1];
    if (type == CFG_CLONE_TYPE_8580 && variant == 1) return "r5";
  }
  if (chip == CHIP_SKPICO && type == CFG_CLONE_TYPE_8580 && variant == 1) return "digiboost";
  return NULL;
}

const char * cfg_clone_persist_text(uint8_t persistence)
{
  if (persistence < ARRAY_LEN(persist_texts)) return persist_texts[persistence];
  return "unknown";
}

int cfg_clone_parse_type(const char *str, uint8_t *type)
{
  if (str == NULL || type == NULL) return -1;
  if (!strcmp(str, "6581") || !strcmp(str, "3")) { *type = CFG_CLONE_TYPE_6581; return 0; }
  if (!strcmp(str, "8580") || !strcmp(str, "2")) { *type = CFG_CLONE_TYPE_8580; return 0; }
  if (str_ieq(str, "fmopl") || !strcmp(str, "4")) { *type = CFG_CLONE_TYPE_FMOPL; return 0; }
  return -1;
}

int cfg_clone_parse_variant(const char *str, uint8_t type, uint8_t *variant)
{
  long v;
  if (str == NULL || variant == NULL) return -1;
  if (parse_int(str, &v) == 0) {
    if (v < 0 || v > CFG_CLONE_VARIANT_MAX) return -1;
    *variant = (uint8_t)v;
    return 0;
  }
  if (str_ieq(str, "default")) { *variant = 0; return 0; }
  if (str_ieq(str, "r2"))   { if (type != CFG_CLONE_TYPE_6581) return -2; *variant = 1; return 0; }
  if (str_ieq(str, "r3"))   { if (type != CFG_CLONE_TYPE_6581) return -2; *variant = 2; return 0; }
  if (str_ieq(str, "r4"))   { if (type != CFG_CLONE_TYPE_6581) return -2; *variant = 3; return 0; }
  if (str_ieq(str, "r4ar")) { if (type != CFG_CLONE_TYPE_6581) return -2; *variant = 4; return 0; }
  if (str_ieq(str, "r5") || str_ieq(str, "digiboost")) {
    if (type != CFG_CLONE_TYPE_8580) return -2;
    *variant = 1;
    return 0;
  }
  if (str_ieq(str, "custom1") || str_ieq(str, "custom2") || str_ieq(str, "custom3")) {
    if (type != CFG_CLONE_TYPE_6581 && type != CFG_CLONE_TYPE_8580) return -2;
    *variant = (uint8_t)(VARIANT_CUSTOM1 + (str[6] - '1'));
    return 0;
  }
  return -1;
}

int cfg_clone_parse_slot(const char *str, int *slot)
{
  long v;
  if (slot == NULL || parse_int(str, &v) != 0 || v < 1 || v > 2) return -1;
  *slot = (int)v;
  return 0;
}

int cfg_clone_parse_mask(const char *str, uint8_t *mask)
{
  long v;
  if (mask == NULL || parse_int(str, &v) != 0 || v < 0 || v > 3) return -1;
  *mask = (uint8_t)v;
  return 0;
}

/**
 * @brief: Append the variants of a mask as "0=default 1=r2".
 *
 */
static void put_variants(char *buf, size_t len, int *pos, uint8_t chip, uint8_t type, uint8_t mask)
{
  int any = 0;
  if (mask == 0) {
    put(buf, len, pos, "none");
    return;
  }
  for (uint8_t v = 0; v <= CFG_CLONE_VARIANT_MAX; v++) {
    if (!(mask & (1u << v))) continue;
    const char *name = cfg_clone_variant_name(chip, type, v);
    if (name != NULL) put(buf, len, pos, "%s%u=%s", any ? " " : "", v, name);
    else put(buf, len, pos, "%s%u", any ? " " : "", v);
    any = 1;
  }
}

int cfg_clone_format_caps(char *buf, size_t len, int socket, int sid, const USBSIDclonecaps *caps)
{
  int pos = 0;
  int any;
  if (buf != NULL && len > 0) buf[0] = '\0';
  if (caps->status != CLONE_OK) {
    put(buf, len, &pos, "Socket %d SID %d: %s\n", socket, sid, cfg_clone_status_text(caps->status));
    return pos;
  }
  put(buf, len, &pos, "Socket %d SID %d: %s\n", socket, sid, cfg_clone_chip_name(caps->chip_type));
  put(buf, len, &pos, "  SID types      : ");
  any = 0;
  if (caps->sid_types & 0x08) { put(buf, len, &pos, "6581"); any = 1; }
  if (caps->sid_types & 0x04) { put(buf, len, &pos, "%s8580", any ? " " : ""); any = 1; }
  if (caps->sid_types & 0x10) { put(buf, len, &pos, "%sFMOpl", any ? " " : ""); any = 1; }
  if (!any) put(buf, len, &pos, "none");
  /* Skip the variant lines of a SID without types */
  if (any) {
    put(buf, len, &pos, "\n  6581 variants  : ");
    put_variants(buf, len, &pos, caps->chip_type, CFG_CLONE_TYPE_6581, caps->variants_6581);
    put(buf, len, &pos, "\n  8580 variants  : ");
    put_variants(buf, len, &pos, caps->chip_type, CFG_CLONE_TYPE_8580, caps->variants_8580);
    if (caps->variants_fmopl != 0) {
      put(buf, len, &pos, "\n  FMOpl variants : ");
      put_variants(buf, len, &pos, caps->chip_type, CFG_CLONE_TYPE_FMOPL, caps->variants_fmopl);
    }
  }
  put(buf, len, &pos, "\n  Persistence    : %s\n",cfg_clone_persist_text(caps->persistence));
  put(buf, len, &pos, "  Flags          :");
  any = 0;
  for (size_t i = 0; i < ARRAY_LEN(flag_names); i++) {
    if (caps->flags & flag_names[i].bit) { put(buf, len, &pos, " %s", flag_names[i].name); any = 1; }
  }
  if (!any) put(buf, len, &pos, " none");
  put(buf, len, &pos, "\n");
  if ((caps->flags & CLONE_CAPF_SID_OK) && (caps->flags & CLONE_CAPF_SET_TYPE)
      && !(caps->flags & CLONE_CAPF_READ_TYPE)) {
    put(buf, len, &pos, "  Readback       : none, type changes are not verified, sent from board config at boot\n");
  }
  return pos;
}

/**
 * @brief: Return text for a type change the board did not persist.
 *
 */
static const char * unsaved_text(uint8_t persistence)
{
  switch (persistence) {
    case CLONE_PERSIST_VOLATILE: return "no, reverts on power cycle, --clone-sync does not store it in the chip";
    case CLONE_PERSIST_AUTO:     return "no, change not verified, board config not saved";
    case CLONE_PERSIST_EXPLICIT: return "no, volatile until --clone-sync runs the chip save";
    default:                     return "no";
  }
}

int cfg_clone_format_set(char *buf, size_t len, int socket, int sid, uint8_t chip, uint8_t persistence,
                         const USBSIDcloneresult *res)
{
  int pos = 0;
  if (buf != NULL && len > 0) buf[0] = '\0';
  if (res->status != CLONE_OK) {
    put(buf, len, &pos, "Socket %d SID %d: type change failed: %s\n", socket, sid, cfg_clone_status_text(res->status));
    return pos;
  }
  const char *name = cfg_clone_variant_name(chip, res->type, res->variant);
  put(buf, len, &pos, "Socket %d SID %d (%s): applied type %s, variant %u", socket, sid,
      cfg_clone_chip_name(chip), cfg_clone_type_name(res->type), res->variant);
  if (name != NULL) put(buf, len, &pos, " (%s)", name);
  put(buf, len, &pos, ", persisted: %s\n", res->persisted ? "yes" : unsaved_text(persistence));
  return pos;
}

uint8_t cfg_clone_sync_present(const uint8_t sockcfg[USBSID_SOCKETCONFIG_LEN])
{
  uint8_t present = 0;
  for (int s = 0; s < 2; s++) {
    uint8_t state = sockcfg[s == 0 ? 2 : 5];  /* enabled << 4 | dualsid */
    uint8_t types = sockcfg[s == 0 ? 4 : 7];  /* SID 1 type << 4 | SID 2 type */
    if (!(state >> 4)) continue;
    if ((types >> 4) != CFG_CLONE_TYPE_NA) present |= (uint8_t)(1u << (s * 2));
    if ((state & 0x0F) && (types & 0x0F) != CFG_CLONE_TYPE_NA) present |= (uint8_t)(2u << (s * 2));
  }
  return present;
}

int cfg_clone_sync_failed(const uint8_t status[USBSID_CLONE_REPLY_LEN], uint8_t present)
{
  int synced = 0;
  for (int i = 0; i < USBSID_CLONE_REPLY_LEN; i++) {
    if (status[i] == CFG_CLONE_SYNC_NOT_SELECTED) continue;
    if (status[i] == CLONE_OK) { synced = 1; continue; }
    if (!(present & (1u << i))) continue;
    return 1;
  }
  return !synced;
}

int cfg_clone_format_sync(char *buf, size_t len, const uint8_t status[USBSID_CLONE_REPLY_LEN])
{
  int pos = 0;
  if (buf != NULL && len > 0) buf[0] = '\0';
  for (int i = 0; i < USBSID_CLONE_REPLY_LEN; i++) {
    put(buf, len, &pos, "Socket %d SID %d: %s\n", (i / 2) + 1, (i % 2) + 1,
        status[i] == CFG_CLONE_SYNC_NOT_SELECTED ? "not selected" : cfg_clone_status_text(status[i]));
  }
  return pos;
}

/**
 * @brief: Probe CLONE_CAPS and refuse when the board is busy.
 *
 * @param chip: Receives socket ChipType when the probe answers
 * @param flags: Receives CLONE_CAPF_* flags when the probe answers, else 0
 * @param persistence: Receives ClonePersist when the probe answers,
 *   else CLONE_PERSIST_COUNT
 * @return: CFG_CLONE_EXIT_OK to go on, else the exit code, text is printed
 */
static int probe_busy(USBSIDitf us, int socket, int sid, uint8_t *chip, uint8_t *flags, uint8_t *persistence)
{
  USBSIDclonecaps caps;
  memset(&caps, 0, sizeof caps);
  if (clonecaps_USBSID(us, socket, sid, &caps) != 0) {
    printf("Clone command failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  if (caps.status == CLONE_ERR_BUSY) {
    printf("Not sending anything, %s\n", cfg_clone_status_text(CLONE_ERR_BUSY));
    return CFG_CLONE_EXIT_FAIL;
  }
  if (chip != NULL) *chip = (caps.status == CLONE_OK) ? caps.chip_type : CHIP_COUNT;
  if (flags != NULL) *flags = (caps.status == CLONE_OK) ? caps.flags : 0;
  if (persistence != NULL) *persistence = (caps.status == CLONE_OK) ? caps.persistence : CLONE_PERSIST_COUNT;
  return CFG_CLONE_EXIT_OK;
}

int cfg_clone_caps(USBSIDitf us, int socket, int sid)
{
  int explicit_slot = (socket != 0 && sid != 0);
  int rc = CFG_CLONE_EXIT_OK;
  char text[1024];
  for (int s = 1; s <= 2; s++) {
    if (socket != 0 && s != socket) continue;
    for (int n = 1; n <= 2; n++) {
      if (sid != 0 && n != sid) continue;
      USBSIDclonecaps caps;
      memset(&caps, 0, sizeof caps);
      if (clonecaps_USBSID(us, s, n, &caps) != 0) {
        printf("Clone caps failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
        return CFG_CLONE_EXIT_FAIL;
      }
      cfg_clone_format_caps(text, sizeof text, s, n, &caps);
      fputs(text, stdout);
      /* A listing shows absent slots as text only, a named slot must be OK */
      if (explicit_slot && caps.status != CLONE_OK) rc = CFG_CLONE_EXIT_FAIL;
    }
  }
  return rc;
}

/**
 * @brief: Name the command form for socket 2 after a dual SID refusal.
 *
 */
static void hint_socket_two(const char *opt)
{
  const char *args = "TYPE [VARIANT]";
  if (!strcmp(opt, "--clone-get")) args = "[KEY ...|all]";
  else if (!strcmp(opt, "--clone-set")) args = "KEY=VALUE ...";
  printf("Hint: for the chip in socket 2 use: %s 2 1 %s\n", opt, args);
}

static int se_check_set_type(USBSIDitf us, int socket, uint8_t type, int custom);
static int arm_cs2_gate(USBSIDitf us, const char *opt, int socket, int sid);

int cfg_clone_set_type(USBSIDitf us, int socket, int sid, uint8_t type, uint8_t variant)
{
  uint8_t chip = CHIP_COUNT;
  uint8_t flags = 0;
  uint8_t persistence = CLONE_PERSIST_COUNT;
  USBSIDcloneresult res;
  char text[512];
  int rc;
  if (socket < 1 || socket > 2 || sid < 1 || sid > 2) {
    printf("Socket and SID must be 1 or 2\n");
    return CFG_CLONE_EXIT_REFUSED;
  }
  rc = probe_busy(us, socket, sid, &chip, &flags, &persistence);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  /* Flag shows once a board knows its line,
   * else the firmware refuses this type itself */
  if (type == CFG_CLONE_TYPE_FMOPL && chip == CHIP_SKPICO && (flags & CLONE_CAPF_SKPICO_U64)) {
    printf("Refused: %s\n", CLONE_SK_U64_FMOPL_TEXT);
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (chip == CHIP_ARM2SID) {
    rc = arm_cs2_gate(us, "--clone-set-type", socket, sid);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  /* Refuse a custom model whose core differs from the type */
  {
    int custom = 0;
    if (chip == CHIP_SIDEMU && sid == 1 && (type == CFG_CLONE_TYPE_6581 || type == CFG_CLONE_TYPE_8580) &&
        cfg_clone_model_is_custom(variant, &custom)) {
      rc = se_check_set_type(us, socket, type, custom);
      if (rc != CFG_CLONE_EXIT_OK) return rc;
    }
  }
  memset(&res, 0, sizeof res);
  printf("Setting socket %d SID %d to %s variant %u, this can take several seconds\n",
         socket, sid, cfg_clone_type_name(type), variant);
  if (cloneset_USBSID(us, socket, sid, type, variant, &res) != 0) {
    printf("Clone set type failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  cfg_clone_format_set(text, sizeof text, socket, sid, chip, persistence, &res);
  fputs(text, stdout);
  /* Tell dual SID off from a disabled socket by the socket config */
  if (sid == 2 && res.status == CLONE_ERR_NO_SOCKET) {
    uint8_t sockcfg[USBSID_SOCKETCONFIG_LEN] = {0};
    if (refreshsocketconfig_USBSID(us, sockcfg) == USBSID_SOCKETCONFIG_LEN) {
      uint8_t state = sockcfg[socket == 1 ? 2 : 5];
      if ((state >> 4) && !(state & 0x0F)) hint_socket_two("--clone-set-type");
    }
  }
  return (res.status == CLONE_OK) ? CFG_CLONE_EXIT_OK : CFG_CLONE_EXIT_FAIL;
}

int cfg_clone_sync(USBSIDitf us, uint8_t mask)
{
  uint8_t status[USBSID_CLONE_REPLY_LEN] = {0};
  uint8_t sockcfg[USBSID_SOCKETCONFIG_LEN] = {0};
  uint8_t present = 0x0F;  /* One bit per reply byte */
  char text[512];
  int rc;
  if (mask > 3) {
    printf("Socket mask must be 0 to 3\n");
    return CFG_CLONE_EXIT_REFUSED;
  }
  /* Probe the first selected socket, busy is a board wide state */
  rc = probe_busy(us, (mask == 2) ? 2 : 1, 1, NULL, NULL, NULL);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  /* Count every SID as present when the socket config read fails */
  if (refreshsocketconfig_USBSID(us, sockcfg) == USBSID_SOCKETCONFIG_LEN) {
    present = cfg_clone_sync_present(sockcfg);
  }
  printf("Syncing clone chips (saves the chips and the board config), this can take several seconds\n");
  if (clonesync_USBSID(us, mask, status) != 0) {
    printf("Clone sync failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  cfg_clone_format_sync(text, sizeof text, status);
  fputs(text, stdout);
  if (memchr(status, CLONE_OK, sizeof status) == NULL) printf("Nothing synced: no selected SID reports OK\n");
  return cfg_clone_sync_failed(status, present) ? CFG_CLONE_EXIT_FAIL : CFG_CLONE_EXIT_OK;
}

int cfg_clone_is_opt(const char *arg)
{
  return arg != NULL && (!strcmp(arg, "--clone-caps") || !strcmp(arg, "--clone-set-type") ||
                         !strcmp(arg, "--clone-sync") || !strcmp(arg, "--clone-keys") ||
                         !strcmp(arg, "--clone-get") || !strcmp(arg, "--clone-set") ||
                         !strcmp(arg, "--clone-dry-run") || !strcmp(arg, "--clone-chip"));
}

/**
 * @brief: Return 1 when argv[i] exists and is a value, not an option.
 *
 */
static int has_value(int argc, char **argv, int i)
{
  return i < argc && argv[i] != NULL && argv[i][0] != '-';
}

/* Raw settings: --clone-keys, --clone-get, --clone-set */

/* Set by Ctrl+C, stops a running session between two steps */
static volatile int cancel_flag = 0;

static void on_sigint(int sig)
{
  (void)sig;
  cancel_flag = 1;
  signal(SIGINT, SIG_DFL);  /* A second Ctrl+C ends a read the driver never returns from */
}

/**
 * @brief: Return 1 when an exact option is anywhere in argv. A modifier
 * works wherever it is given.
 *
 */
static int argv_has(int argc, char **argv, const char *opt)
{
  for (int i = 1; i < argc; i++) {
    if (argv[i] != NULL && !strcmp(argv[i], opt)) return 1;
  }
  return 0;
}

/**
 * @brief: Return the chip of --clone-chip, -1 when absent, -2 when invalid (text printed).
 *
 */
static int arg_chip(int argc, char **argv)
{
  for (int i = 1; i < argc; i++) {
    uint8_t chip;
    if (argv[i] == NULL || strcmp(argv[i], "--clone-chip") != 0) continue;
    if (!has_value(argc, argv, i + 1) || cfg_clone_chip_from_name(argv[i + 1], &chip) != 0) {
      printf("--clone-chip requires a chip name: pdsid, armsid, arm2sid, skpico, sidemu, fpgasid, backsid or tesid\n");
      return -2;
    }
    return chip;
  }
  return -1;
}

/**
 * @brief: Return 1 for a chip with one config endpoint at the first SID address of its socket.
 *
 */
static int single_endpoint(int chip)
{
  return chip == CHIP_SKPICO || chip == CHIP_FPGASID;
}

/* Board and socket state of one get or set */
typedef struct CloneCtx {
  USBSIDitf us;      /* NULL without a board */
  int socket;        /* 1 or 2 */
  int sid;           /* 1 or 2 */
  int given;         /* ChipType of --clone-chip, -1 none */
  int dry_run;
  const char *opt;   /* Option name of the command, for hints */
  uint8_t chip;      /* ChipType the keys belong to */
  uint8_t base;      /* Chip base address */
  USBSIDclonecaps caps;
  uint8_t sockcfg[USBSID_SOCKETCONFIG_LEN];
} CloneCtx;

/**
 * @brief: Notice that the typed SID number of a single endpoint chip has no effect.
 *
 */
static void notice_n_ignored(void)
{
  fprintf(stderr, "N ignored, key names pick the SID\n");
}

/**
 * @brief: Print the SKPico warnings of a profile image on stderr, stdout
 * keeps KEY=VALUE lines. A dual SID warning needs the socket config.
 *
 */
static void print_sk_warnings(const CloneCtx *c, const CloneRaw *raw)
{
  int dualsid = (c->us != NULL) && (c->sockcfg[c->socket == 1 ? 2 : 5] & 0x0F);
  unsigned bits = cfg_clone_sk_warnings(raw, dualsid);
  for (unsigned bit = 1; bit != 0 && bit <= bits; bit <<= 1) {
    if (bits & bit) fprintf(stderr, "Warning: %s\n", cfg_clone_sk_warning_text(bit));
  }
}

/**
 * @brief: Map a gate refusal to an exit code: board state and transport are
 * a failure, everything else is a refusal.
 *
 */
static int gate_exit_code(CloneGateReason reason)
{
  if (reason == CLONE_GATE_CAPS_BUSY || reason == CLONE_GATE_ACK_UNKNOWN) return CFG_CLONE_EXIT_FAIL;
  return CFG_CLONE_EXIT_REFUSED;
}

/**
 * @brief: Run the gate (CLONE_CAPS, ack, socket state) and fix chip and base.
 *
 * @param ack: CloneAckState of the READ_CONFIGACK of this session
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int ctx_gate(CloneCtx *c, int ack)
{
  CloneGateInput in;
  CloneGateReason reason;
  uint8_t enabled = c->sockcfg[c->socket == 1 ? 2 : 5];
  uint8_t ids = c->sockcfg[c->socket == 1 ? 8 : 9];
  uint8_t id;
  memset(&in, 0, sizeof in);
  /* Without --clone-chip the socket chip serves as key chip,
   * any bus chip passes this step */
  in.key_chip = (c->given >= 0) ? (uint8_t)c->given
              : (cfg_clone_chip_has_bus(c->caps.chip_type) ? c->caps.chip_type : (uint8_t)CHIP_PDSID);
  in.caps_status = c->caps.status;
  in.caps_chip = c->caps.chip_type;
  in.caps_flags = c->caps.flags;
  in.ack = ack;
  in.mirrored = c->sockcfg[10] & 0x01;
  in.socket_enabled = (enabled >> 4) & 0x0F;
  in.sid = (uint8_t)c->sid;
  in.dualsid = enabled & 0x0F;
  reason = cfg_clone_gate(&in);
  if (reason != CLONE_GATE_OK) {
    printf("Refused: %s", cfg_clone_gate_text(reason));
    if (reason == CLONE_GATE_CAPS_STATUS) printf(" (%s)", cfg_clone_status_text(c->caps.status));
    printf("\n");
    if (reason == CLONE_GATE_NO_DUALSID) hint_socket_two(c->opt);
    return gate_exit_code(reason);
  }
  c->chip = in.key_chip;
  if (!cfg_clone_chip_supported(c->chip)) {
    printf("Refused: keys of %s are not implemented in this version\n", cfg_clone_chip_name(c->chip));
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (c->sid > cfg_clone_chip_max_sid(c->chip)) {
    printf("Refused: %s answers for one SID, N must be 1\n", cfg_clone_chip_name(c->chip));
    return CFG_CLONE_EXIT_REFUSED;
  }
  id = (c->sid == 1) ? (ids & 0x0F) : ((ids >> 4) & 0x0F);
  if (id > 3) {
    printf("Refused: socket %d SID %d has no address in the board config\n", c->socket, c->sid);
    return CFG_CLONE_EXIT_REFUSED;
  }
  c->base = (uint8_t)(id * 0x20);
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Open a get or set: without a board the chip comes from --clone-chip,
 * with a board firmware version, CLONE_CAPS and socket config are read.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int ctx_open(CloneCtx *c, const char *opt, USBSIDitf us, int socket, int sid, int given, int dry_run)
{
  int fw;
  memset(c, 0, sizeof *c);
  c->opt = opt;
  c->us = us;
  c->socket = socket;
  c->sid = sid;
  c->given = given;
  c->dry_run = dry_run;
  if (socket < 1 || socket > 2 || sid < 1 || sid > 2) {
    printf("Socket and SID must be 1 or 2\n");
    return CFG_CLONE_EXIT_REFUSED;
  }
  /* Keys of these chips name their SID, N does not matter for the session */
  if (given >= 0 && single_endpoint(given) && sid != 1) {
    notice_n_ignored();
    c->sid = sid = 1;
  }
  if (us == NULL) {
    if (given < 0) {
      printf("Without a board a dry run needs --clone-chip NAME\n");
      return CFG_CLONE_EXIT_REFUSED;
    }
    c->chip = (uint8_t)given;
    if (!cfg_clone_chip_supported(c->chip)) {
      printf("Refused: keys of %s are not implemented in this version\n", cfg_clone_chip_name(c->chip));
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (sid > cfg_clone_chip_max_sid(c->chip)) {
      printf("Refused: %s answers for one SID, N must be 1\n", cfg_clone_chip_name(c->chip));
      return CFG_CLONE_EXIT_REFUSED;
    }
    return CFG_CLONE_EXIT_OK;
  }
  fw = getfirmwareversionint_USBSID(us);
  if (fw < USBSID_FW_VERSION_CLONE) {
    printf("Clone command failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  if (clonecaps_USBSID(us, socket, sid, &c->caps) != 0) {
    printf("Clone caps failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  if (sid != 1 && c->caps.status == CLONE_OK && single_endpoint(c->caps.chip_type)) {
    notice_n_ignored();
    c->sid = sid = 1;
    if (clonecaps_USBSID(us, socket, sid, &c->caps) != 0) {
      printf("Clone caps failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
      return CFG_CLONE_EXIT_FAIL;
    }
  }
  if (refreshsocketconfig_USBSID(us, c->sockcfg) != USBSID_SOCKETCONFIG_LEN) {
    printf("Could not read the socket config of the board\n");
    return CFG_CLONE_EXIT_FAIL;
  }
  /* Ack is checked again before each of the sessions */
  return ctx_gate(c, CLONE_ACK_OK);
}

/**
 * @brief: Print a session failure. An ARM2SID emulation mode 1 or 2 in
 * the SID 1 image left replaces identity text with text of that mode.
 *
 */
static void print_session_failure(const CloneBusResult *res, const CloneRaw *left)
{
  static const char * const stages[] = { "none", "setup", "enter", "body", "exit" };
  int stage = (res->stage >= 0 && res->stage <= CLONE_STAGE_EXIT) ? res->stage : 0;
  char mode_text[2 * CLONE_CHIPS_ERR_LEN];
  printf("Chip session failed (%s block, step %d): %s\n", stages[stage], res->step, res->error);
  if (cfg_clone_arm_right_text(left, mode_text, sizeof mode_text) == 0)
    printf("%s\n", mode_text);
  else if (res->stage == CLONE_STAGE_ENTER && strstr(res->error, "expect failed") != NULL)
    printf("The identity check failed: the chip does not answer as the chip type of the board config, nothing was written\n");
  if (res->exit_error[0] != '\0')
    printf("The exit block failed: %s. The chip can still be in config mode, power cycle the SID\n", res->exit_error);
}

/**
 * @brief: Run one session on the board: whitelist, CLONE_CAPS, READ_CONFIGACK, gate, plan.
 *
 * @return: CFG_CLONE_EXIT_OK when the plan ran, res->ok holds its outcome,
 * else a refusal exit code, text is printed
 */
static int session_exec(CloneCtx *c, const CloneChipPlan *plan, CloneBusResult *res)
{
  CloneBusPlan view;
  CloneBusOpts opts;
  CloneUsbBus bus;
  char err[CLONE_CHIPS_ERR_LEN];
  void (*old)(int);
  int rc;
  cfg_clone_plan_view(plan, &view);
  if (cfg_clone_check_plan(plan->chip, &view, err, sizeof err) != 0) {
    printf("%s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  /* Caps again: board state can change between sessions of one command */
  if (clonecaps_USBSID(c->us, c->socket, c->sid, &c->caps) != 0) {
    printf("Clone caps failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  rc = ctx_gate(c, cfg_clone_usb_begin(&bus, c->us));
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  cfg_clone_bus_opts_default(&opts);
  opts.base = c->base;
  cancel_flag = 0;
  opts.cancel = &cancel_flag;
  old = signal(SIGINT, on_sigint);
  cfg_clone_run_plan(cfg_clone_usb_ops(), &bus, &view, &opts, res);
  signal(SIGINT, old == SIG_ERR ? SIG_DFL : old);
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Read ARM2SID emulation mode, pin connection, map0 and map4
 * through SID 1 of the same socket.
 *
 * @return: 0 with raw filled, -1 when the read fails
 */
static int left_channel_read(const CloneCtx *c, CloneRaw *raw)
{
  static const char * const names[] = { "emulation", "connection", "map0", "map4" };
  CloneCtx left = *c;
  const CloneKey *k[4];
  CloneChipPlan plan;
  CloneBusResult res;
  char err[CLONE_CHIPS_ERR_LEN];
  left.sid = 1;
  for (size_t i = 0; i < 4; i++)
    if (cfg_clone_key_find(CHIP_ARM2SID, names[i], &k[i]) != 0) return -1;
  if (cfg_clone_build_read(CHIP_ARM2SID, k, 4, &plan, err, sizeof err) != 0) return -1;
  if (session_exec(&left, &plan, &res) != CFG_CLONE_EXIT_OK) return -1;
  if (res.exit_error[0] != '\0')
    printf("The exit block of the SID 1 mode read failed: %s. Power cycle the SID\n", res.exit_error);
  if (!res.ok || cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, raw, err, sizeof err) != 0) return -1;
  return 0;
}

/**
 * @brief: Refuse an ARM2SID target the map of socket 1 SID 1 places behind CS2.
 * Reads the map through socket 1 SID 1, writes nothing. A target on socket 1
 * SID 1, a socket 1 that is off, mirrored or no ARM2SID, and a failed map
 * read pass: a command session reports them as before.
 *
 * @return: CFG_CLONE_EXIT_OK to go on, CFG_CLONE_EXIT_REFUSED with the text printed
 */
static int arm_cs2_gate(USBSIDitf us, const char *opt, int socket, int sid)
{
  CloneCtx m;
  CloneRaw map;
  char text[2 * CLONE_CHIPS_ERR_LEN];
  if (us == NULL || (socket == 1 && sid != 2)) return CFG_CLONE_EXIT_OK;
  memset(&m, 0, sizeof m);
  m.opt = opt;
  m.us = us;
  m.socket = 1;
  m.sid = 1;
  m.given = CHIP_ARM2SID;
  if (refreshsocketconfig_USBSID(us, m.sockcfg) != USBSID_SOCKETCONFIG_LEN) return CFG_CLONE_EXIT_OK;
  if (!((m.sockcfg[2] >> 4) & 0x0F) || (m.sockcfg[10] & 0x01)) return CFG_CLONE_EXIT_OK;
  if (clonecaps_USBSID(us, 1, 1, &m.caps) != 0 || m.caps.status != CLONE_OK ||
      m.caps.chip_type != CHIP_ARM2SID) return CFG_CLONE_EXIT_OK;
  m.chip = CHIP_ARM2SID;
  if (left_channel_read(&m, &map) != 0) return CFG_CLONE_EXIT_OK;
  if (cfg_clone_arm_cs2_text(&map, socket, sid, text, sizeof text) < 0) return CFG_CLONE_EXIT_OK;
  printf("Refused: %s\n", text);
  return CFG_CLONE_EXIT_REFUSED;
}

/**
 * @brief: Run one session and print its failure.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int session_run(CloneCtx *c, const CloneChipPlan *plan, CloneBusResult *res)
{
  int rc = session_exec(c, plan, res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (!res->ok) {
    CloneRaw left;
    int have_left = cfg_clone_arm_right_failed(c->chip, c->sid, res) && left_channel_read(c, &left) == 0;
    print_session_failure(res, have_left ? &left : NULL);
    return CFG_CLONE_EXIT_FAIL;
  }
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Print a plan as dry-run recorder text.
 *
 */
static void dry_print(const char *title, const CloneChipPlan *plan, uint8_t base)
{
  static char text[16384];
  char err[CLONE_CHIPS_ERR_LEN];
  CloneBusPlan view;
  cfg_clone_plan_view(plan, &view);
  printf("%s\n", title);
  if (cfg_clone_check_plan(plan->chip, &view, err, sizeof err) != 0) {
    printf("%s\n", err);
    return;
  }
  cfg_clone_dry_run(&view, base, text, sizeof text);
  fputs(text, stdout);
}

static void dry_header(const CloneCtx *c, const char *what)
{
  printf("Dry run: %s, socket %d SID %d, %s\n", what, c->socket, c->sid, cfg_clone_chip_name(c->chip));
  if (c->us == NULL)
    printf("No board used: chip base assumed $%02X, offsets in the plan are relative to the chip base\n", c->base);
  else
    printf("Chip base $%02X, offsets in the plan are relative to it. Nothing is sent to the chip\n", c->base);
}

/**
 * @brief: Collect keys of a get: no names or "all" means every key of the chip.
 *
 * @return: Key count, or -1 when a name is refused (text printed)
 */
static int collect_keys(uint8_t chip, char **names, int n_names, const CloneKey **keys, size_t max)
{
  size_t n = 0;
  if (n_names == 0 || (n_names == 1 && !strcmp(names[0], "all"))) {
    n = cfg_clone_chip_keys(chip, keys, max);
    return (int)(n > max ? max : n);
  }
  for (int i = 0; i < n_names; i++) {
    const CloneKey *k = NULL;
    int rc = cfg_clone_key_find(chip, names[i], &k);
    int dup = 0;
    if (rc == CLONE_KEY_LATER) {
      printf("--clone-get: key '%s' is not available in this version\n", names[i]);
      return -1;
    }
    if (rc != 0) {
      printf("--clone-get: unknown key '%s' for %s, list them with --clone-keys %s\n", names[i],
             cfg_clone_chip_name(chip), cfg_clone_chip_cli_name(chip));
      return -1;
    }
    for (size_t j = 0; j < n; j++) if (keys[j] == k) dup = 1;
    if (!dup && n < max) keys[n++] = k;
  }
  return (int)n;
}

/**
 * @brief: Return the first key of a chip, used to build plans that need a key list.
 *
 */
static const CloneKey * any_key(uint8_t chip)
{
  const CloneKey *k[1] = { NULL };
  cfg_clone_chip_keys(chip, k, 1);
  return k[0];
}

/**
 * @brief: Read the whole SKPico profile in one session,
 * decode identity and firmware line.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int sk_read(CloneCtx *c, CloneRaw *raw, int dry_run)
{
  const CloneKey *k = any_key(CHIP_SKPICO);
  CloneChipPlan plan;
  CloneBusResult res;
  char err[CLONE_CHIPS_ERR_LEN];
  int rc;
  if (cfg_clone_build_read(CHIP_SKPICO, &k, 1, &plan, err, sizeof err) != 0) {
    printf("%s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (dry_run) {
    dry_print("Session: read the profile (identity check, version string, 64 profile bytes)", &plan, c->base);
    return CFG_CLONE_EXIT_OK;
  }
  rc = session_run(c, &plan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, raw, err, sizeof err) != 0) {
    printf("Chip read failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Print the keys of a get from an image.
 *
 */
static void print_values(const CloneKey * const *keys, int n, const CloneRaw *raw)
{
  char text[96];
  for (int i = 0; i < n; i++) {
    cfg_clone_key_format_raw(keys[i], raw, text, sizeof text);
    printf("%s=%s\n", keys[i]->name, text);
  }
}

/**
 * @brief: Get the keys of an FPGASID: a probe session, then one session per SID.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int fs_get(CloneCtx *c, int dry_run, char **names, int n_names)
{
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  const CloneKey *use[CLONE_CHIPS_MAX_KEYS];
  CloneChipPlan plan;
  CloneBusResult res;
  CloneRaw raw;
  char err[CLONE_CHIPS_ERR_LEN];
  int n, nu = 0, all, rev = 7, rc;
  all = (n_names == 0 || (n_names == 1 && !strcmp(names[0], "all")));
  n = collect_keys(c->chip, names, n_names, keys, CLONE_CHIPS_MAX_KEYS);
  if (n < 0) return CFG_CLONE_EXIT_REFUSED;
  for (int i = 0; i < n; i++) {
    if (keys[i]->flags & CLONE_KEYF_WRITEONLY) {
      if (all) continue;
      printf("--clone-get: key '%s' is write only, the chip has no readback\n", keys[i]->name);
      return CFG_CLONE_EXIT_REFUSED;
    }
    use[nu++] = keys[i];
  }
  if (cfg_clone_fs_build_probe(use, (size_t)nu, &plan, err, sizeof err) != 0) {
    printf("--clone-get: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (!dry_run) {
    rc = session_run(c, &plan, &res);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
    if (cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
      printf("Chip read failed: %s\n", err);
      return CFG_CLONE_EXIT_FAIL;
    }
    rev = raw.val[0x03];
  } else {
    dry_header(c, "read");
    dry_print("Session: probe (diag mode, identifier check, revision, diag registers)", &plan, c->base);
  }
  /* SID 2 keys need the swap mode of FPGA revision 7 */
  if (rev < FS_SWAP_MIN_REV_CLI) {
    int m = 0;
    for (int i = 0; i < nu; i++) {
      if (cfg_clone_fs_key_sids(use[i]) == 2) {
        if (!all) {
          printf("--clone-get: key '%s' needs FPGA revision %d or higher, this chip has revision %d\n",
                 use[i]->name, FS_SWAP_MIN_REV_CLI, rev);
          return CFG_CLONE_EXIT_REFUSED;
        }
        continue;
      }
      use[m++] = use[i];
    }
    nu = m;
  }
  for (int s = 1; s <= 2; s++) {
    int want = 0;
    for (int i = 0; i < nu; i++) if (cfg_clone_fs_key_sids(use[i]) & (1 << (s - 1))) want = 1;
    if (!want) continue;
    if (s == 2 && rev < FS_SWAP_MIN_REV_CLI) continue;  /* The leds key only */
    if (cfg_clone_fs_build_read(s, use, (size_t)nu, &plan, err, sizeof err) != 0) {
      if (strstr(err, "no register") != NULL) continue;
      printf("--clone-get: %s\n", err);
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (dry_run) {
      char title[64];
      snprintf(title, sizeof title, "Session: read the config registers of SID %d", s);
      dry_print(title, &plan, c->base);
      continue;
    }
    rc = session_run(c, &plan, &res);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
    if (cfg_clone_plan_raw_add(&plan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
      printf("Chip read failed: %s\n", err);
      return CFG_CLONE_EXIT_FAIL;
    }
  }
  if (!dry_run) print_values(use, nu, &raw);
  return CFG_CLONE_EXIT_OK;
}

static int cfg_clone_get(USBSIDitf us, int socket, int sid, int given, int dry_run, char **names, int n_names)
{
  CloneCtx c;
  const CloneKey *keys[CLONE_CHIPS_MAX_KEYS];
  const CloneKey *use[CLONE_CHIPS_MAX_KEYS];
  CloneChipPlan plan;
  CloneBusResult res;
  CloneRaw raw;
  char err[CLONE_CHIPS_ERR_LEN];
  int n, n_read, nu = 0, rc, all;
  rc = ctx_open(&c, "--clone-get", us, socket, sid, given, dry_run);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (c.chip == CHIP_FPGASID) return fs_get(&c, dry_run, names, n_names);
  if (c.chip == CHIP_TESID) {
    printf("Refused: TESID keys are write only, the chip has no readback\n");
    return CFG_CLONE_EXIT_REFUSED;
  }
  all = (n_names == 0 || (n_names == 1 && !strcmp(names[0], "all")));
  n = collect_keys(c.chip, names, n_names, keys, CLONE_CHIPS_MAX_KEYS);
  if (n < 0) return CFG_CLONE_EXIT_REFUSED;
  /* Read keys behind index n for the map note, print none of them */
  n_read = (int)cfg_clone_arm_note_keys(keys, (size_t)n, CLONE_CHIPS_MAX_KEYS);
  if (cfg_clone_build_read(c.chip, keys, (size_t)n_read, &plan, err, sizeof err) != 0) {
    printf("--clone-get: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (dry_run) {
    dry_header(&c, "read");
    printf("Keys:");
    for (int i = 0; i < n; i++) printf(" %s", keys[i]->name);
    printf("\n");
    dry_print("Session: read", &plan, c.base);
    return CFG_CLONE_EXIT_OK;
  }
  if (c.chip == CHIP_ARM2SID) {
    rc = arm_cs2_gate(c.us, c.opt, c.socket, c.sid);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  rc = session_run(&c, &plan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
    printf("Chip read failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  /* SKPico: a key of the other firmware line is dropped from all and refused by name */
  for (int i = 0; i < n; i++) {
    if (c.chip == CHIP_SKPICO && (keys[i]->flags & CLONE_KEYF_U64ONLY) && !raw.u64fw) {
      if (all) continue;
      printf("--clone-get: key '%s' exists on SKPico U64 firmware only, this chip runs the regular firmware\n", keys[i]->name);
      return CFG_CLONE_EXIT_REFUSED;
    }
    use[nu++] = keys[i];
  }
  print_values(use, nu, &raw);
  if (c.chip == CHIP_SKPICO) print_sk_warnings(&c, &raw);
  {
    char note[2 * CLONE_CHIPS_ERR_LEN];
    if (cfg_clone_arm_map_note(use, (size_t)nu, &raw, note, sizeof note) > 0) fprintf(stderr, "Note: %s\n", note);
  }
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Describe the CLONE_SET_SIDTYPE frame of a type key for a dry run.
 *
 * @return: CFG_CLONE_EXIT_OK or CFG_CLONE_EXIT_REFUSED when the value cannot be routed
 */
static int dry_print_route(const CloneCtx *c, const CloneSetPair *pair, int n, int custom_flags)
{
  uint8_t type = 0, variant = 0;
  char err[CLONE_CHIPS_ERR_LEN];
  if (cfg_clone_route_type(pair->key, pair->value, custom_flags, &type, &variant, err, sizeof err) != 0) {
    printf("Type key %s: %s\n", pair->key->name, err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  printf("Type key %s routes to CLONE_SET_SIDTYPE: socket %d SID %d type %s variant %u (frame D2 5C %02X %02X %02X %02X)\n",
         pair->key->name, c->socket, n, cfg_clone_type_name(type), variant, c->socket, n, type, variant);
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Read the flags byte of SIDEmu custom model 1..3.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int se_read_flags(CloneCtx *c, int custom, int *flags)
{
  CloneChipPlan plan;
  CloneBusResult res;
  CloneRaw raw;
  char err[CLONE_CHIPS_ERR_LEN];
  int rc;
  if (cfg_clone_build_custom_flags(custom, &plan, err, sizeof err) != 0) {
    printf("Refused: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  rc = session_run(c, &plan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
    printf("Chip read failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  *flags = raw.val[cfg_clone_custom_flags_off(custom)];
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Check a --clone-set-type request for SIDEmu custom model 1..3
 * against model flags of the chip in a socket.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int se_check_set_type(USBSIDitf us, int socket, uint8_t type, int custom)
{
  CloneCtx c;
  char err[CLONE_CHIPS_ERR_LEN];
  uint8_t core = 0;
  int flags = -1, rc;
  rc = ctx_open(&c, "--clone-set-type", us, socket, 1, CHIP_SIDEMU, 0);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  rc = se_read_flags(&c, custom, &flags);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_check_custom_core(custom, flags, type, "the requested SID type is", &core, err, sizeof err) == 0)
    return CFG_CLONE_EXIT_OK;
  printf("--clone-set-type: %s, nothing was set\n", err);
  if (core != 0)
    printf("Hint: use: --clone-set-type %d 1 %s custom%d\n", socket, cfg_clone_type_name(core), custom);
  return CFG_CLONE_EXIT_REFUSED;
}

/**
 * @brief: Run or print the CLONE_SET_SIDTYPE step of one type key.
 *
 * SKPico and FPGASID keys carry their own SID number, others use the command SID.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int type_step(CloneCtx *c, const CloneSetPair *tp, int dry_run)
{
  CloneChipPlan rplan;
  USBSIDcloneresult cres;
  char err[CLONE_CHIPS_ERR_LEN];
  char text[512];
  uint8_t type = 0, variant = 0;
  int custom = 0, flags = -1, rc;
  int n = (c->chip == CHIP_SKPICO || c->chip == CHIP_FPGASID) ? cfg_clone_key_type_sid(tp->key) : c->sid;
  int is_custom = (c->chip == CHIP_SIDEMU) && cfg_clone_model_is_custom(tp->value, &custom);
  if (dry_run) {
    if (is_custom) {
      if (cfg_clone_build_custom_flags(custom, &rplan, err, sizeof err) == 0)
        dry_print("Session: read the custom model flags first", &rplan, c->base);
      printf("The custom model flags are assumed $01 (enabled, 6581 core)\n");
      printf("A live run refuses a core that differs from the SID type of the board config\n");
    }
    return dry_print_route(c, tp, n, is_custom ? 0x01 : -1);
  }
  if (is_custom) {
    rc = se_read_flags(c, custom, &flags);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  if (cfg_clone_route_type(tp->key, tp->value, flags, &type, &variant, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  /* Compare with the board config type, a model key has no type */
  if (is_custom) {
    uint8_t board = c->sockcfg[c->socket == 1 ? 4 : 7] >> 4;
    if (cfg_clone_check_custom_core(custom, flags, board, "the board config SID type is", NULL, err, sizeof err) != 0) {
      printf("--clone-set: %s, nothing was set\n", err);
      printf("Hint: to change type and model use: --clone-set-type %d 1 %s custom%d\n",
             c->socket, cfg_clone_type_name(type), custom);
      return CFG_CLONE_EXIT_REFUSED;
    }
  }
  if (n == 2 && c->chip != CHIP_ARM2SID && !(c->sockcfg[c->socket == 1 ? 2 : 5] & 0x0F)) {
    printf("Refused: %s changes SID 2 and socket %d is not in dual SID mode\n", tp->key->name, c->socket);
    hint_socket_two(c->opt);
    return CFG_CLONE_EXIT_REFUSED;
  }
  memset(&cres, 0, sizeof cres);
  printf("Setting socket %d SID %d to %s variant %u, this can take several seconds\n",
         c->socket, n, cfg_clone_type_name(type), variant);
  if (cloneset_USBSID(c->us, c->socket, n, type, variant, &cres) != 0) {
    printf("Clone set type failed: %s\n", CFG_CLONE_TRANSPORT_TEXT);
    return CFG_CLONE_EXIT_FAIL;
  }
  cfg_clone_format_set(text, sizeof text, c->socket, n, c->chip,
                       (c->caps.status == CLONE_OK) ? c->caps.persistence : CLONE_PERSIST_COUNT, &cres);
  fputs(text, stdout);
  if (cres.status != CLONE_OK) return CFG_CLONE_EXIT_FAIL;
  if (cres.type != type) {
    printf("The board reports type %s, not the requested %s\n", cfg_clone_type_name(cres.type), cfg_clone_type_name(type));
    return CFG_CLONE_EXIT_FAIL;
  }
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Print the verify result of raw pairs.
 *
 * @return: 1 when a value does not match
 */
static int print_verify(const CloneSetPair *pairs, size_t n, const int *result, const int32_t *actual, int u64fw)
{
  int bad = 0;
  for (size_t i = 0; i < n; i++) {
    char want[96], got[96];
    cfg_clone_key_format_value_ex(pairs[i].key, pairs[i].value, u64fw, want, sizeof want);
    if (result[i] == CLONE_VERIFY_OK) {
      printf("%s=%s verified\n", pairs[i].key->name, want);
    } else if (result[i] == CLONE_VERIFY_UNVERIFIED) {
      printf("%s=%s unverified (no readback)\n", pairs[i].key->name, want);
    } else {
      cfg_clone_key_format_value_ex(pairs[i].key, actual[i], u64fw, got, sizeof got);
      printf("%s=%s MISMATCH, the chip reads %s\n", pairs[i].key->name, want, got);
      bad = 1;
    }
  }
  return bad;
}

/**
 * @brief: Set keys of a SKPico: read, type steps, fresh read, one 64 byte write, read back.
 *
 * Firmware line of a read sorts pairs: on the U64 line sid2-type
 * none and pseudo stereo go into a profile write.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int sk_set(CloneCtx *c, int dry_run, const CloneSetPair *in_types, size_t n_in_type,
                  const CloneSetPair *in_raws, size_t n_in_raw)
{
  CloneSetPair types[CLONE_CHIPS_MAX_KEYS];
  CloneSetPair raws[CLONE_CHIPS_MAX_KEYS];
  size_t n_type = 0, n_raw = 0;
  CloneChipPlan wplan;
  CloneRaw raw, vraw;
  char err[CLONE_CHIPS_ERR_LEN];
  int rc, u64 = 0;
  int result[CLONE_CHIPS_MAX_KEYS];
  int32_t actual[CLONE_CHIPS_MAX_KEYS];
  if (dry_run) {
    for (size_t i = 0; i < n_in_type; i++) if (cfg_clone_pair_needs_u64(&in_types[i])) u64 = 1;
    for (size_t i = 0; i < n_in_raw; i++) if (cfg_clone_pair_needs_u64(&in_raws[i])) u64 = 1;
    dry_header(c, "set");
    cfg_clone_assumed_raw_line(CHIP_SKPICO, u64, &raw);
    printf("The profile is assumed to be the default of the %s firmware line\n", u64 ? "U64" : "regular");
    sk_read(c, &raw, 1);
    if (cfg_clone_sk_split(in_types, n_in_type, in_raws, n_in_raw, u64, types, &n_type, raws, &n_raw,
                           err, sizeof err) != 0) {
      printf("--clone-set: %s\n", err);
      return CFG_CLONE_EXIT_REFUSED;
    }
    for (size_t i = 0; i < n_type; i++) {
      rc = type_step(c, &types[i], 1);
      if (rc != CFG_CLONE_EXIT_OK) return rc;
    }
    if (n_raw > 0) {
      if (cfg_clone_build_write(CHIP_SKPICO, raws, n_raw, &raw, &wplan, err, sizeof err) != 0) {
        printf("--clone-set: %s\n", err);
        return CFG_CLONE_EXIT_REFUSED;
      }
      dry_print("Session: write the 64 byte profile and apply it live (nothing is saved to flash)", &wplan, c->base);
      printf("A read session follows to compare the profile with the new values\n");
    }
    for (size_t i = 0; i < n_raw; i++) if (cfg_clone_key_type_sid(raws[i].key) == 2) raw.val[8] = (uint8_t)raws[i].value;
    /* Image is assumed: only the selected value can warn, not board state */
    if (cfg_clone_sk_warnings(&raw, 0) & CLONE_SK_WARN_PST)
      fprintf(stderr, "Warning: %s\n", cfg_clone_sk_warning_text(CLONE_SK_WARN_PST));
    if (cfg_clone_sk_sets_profile_type(raws, n_raw)) fprintf(stderr, "Warning: %s\n", CLONE_SK_PROFILE_TYPE_TEXT);
    return CFG_CLONE_EXIT_OK;
  }
  rc = sk_read(c, &raw, 0);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  u64 = raw.u64fw;
  printf("SKPico firmware line: %s\n", u64 ? "U64" : "regular");
  /* Everything is checked against the line before anything is sent */
  if (cfg_clone_sk_split(in_types, n_in_type, in_raws, n_in_raw, u64, types, &n_type, raws, &n_raw,
                         err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (n_raw > 0 && cfg_clone_build_write(CHIP_SKPICO, raws, n_raw, &raw, &wplan, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  for (size_t i = 0; i < n_type; i++) {
    rc = type_step(c, &types[i], 0);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  if (n_raw == 0) {
    /* A SID 2 type step replaces the type byte of an image read before */
    for (size_t i = 0; i < n_type; i++) if (cfg_clone_key_type_sid(types[i].key) == 2) raw.val[8] = (uint8_t)types[i].value;
    print_sk_warnings(c, &raw);
    return CFG_CLONE_EXIT_OK;
  }
  if (n_type > 0) {
    /* Type step rewrote the profile: read it again */
    rc = sk_read(c, &raw, 0);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
    if (cfg_clone_build_write(CHIP_SKPICO, raws, n_raw, &raw, &wplan, err, sizeof err) != 0) {
      printf("--clone-set: %s\n", err);
      return CFG_CLONE_EXIT_REFUSED;
    }
  }
  /* Warn before writing: a failed session can leave a type in the profile */
  if (cfg_clone_sk_sets_profile_type(raws, n_raw)) fprintf(stderr, "Warning: %s\n", CLONE_SK_PROFILE_TYPE_TEXT);
  {
    CloneBusResult res;
    rc = session_run(c, &wplan, &res);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  rc = sk_read(c, &vraw, 0);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_verify_raw(&vraw, raws, n_raw, result, actual, err, sizeof err) != 0) {
    printf("Chip verify failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  rc = print_verify(raws, n_raw, result, actual, vraw.u64fw) ? CFG_CLONE_EXIT_FAIL : CFG_CLONE_EXIT_OK;
  print_sk_warnings(c, &vraw);
  return rc;
}

/**
 * @brief: Return the SIDs (bit 0 SID 1, bit 1 SID 2) a raw FPGASID pair writes for a revision.
 *
 */
static int fs_pair_sids(const CloneSetPair *p, int rev)
{
  int m = cfg_clone_fs_key_sids(p->key);
  if (p->key->access == CLONE_ACC_FS_LEDS) m = (rev >= FS_SWAP_MIN_REV_CLI) ? 3 : 1;
  return m;
}

/**
 * @brief: Check pairs of an FPGASID set against revision and plan rules,
 * nothing is sent.
 *
 * @return: 0 or -1 with the text printed
 */
static int fs_check_pairs(const CloneSetPair *types, size_t n_type, const CloneSetPair *raws, size_t n_raw, int rev)
{
  CloneRaw assumed;
  CloneChipPlan plan;
  char err[CLONE_CHIPS_ERR_LEN];
  if (cfg_clone_fs_check_rev(types, n_type, raws, n_raw, rev, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return -1;
  }
  cfg_clone_assumed_raw(CHIP_FPGASID, &assumed);
  for (int s = 1; s <= 2; s++) {
    int touched = 0;
    for (size_t i = 0; i < n_raw; i++) if (fs_pair_sids(&raws[i], rev) & (1 << (s - 1))) touched = 1;
    if (touched && cfg_clone_fs_build_write(s, raws, n_raw, &assumed, &plan, err, sizeof err) != 0) {
      printf("--clone-set: %s\n", err);
      return -1;
    }
  }
  return 0;
}

/**
 * @brief: Set keys of an FPGASID: probe, type steps, then a read and a write session per SID.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int fs_set(CloneCtx *c, int dry_run, const CloneSetPair *types, size_t n_type,
                  const CloneSetPair *raws, size_t n_raw)
{
  CloneChipPlan plan, wplan;
  CloneBusResult res;
  CloneRaw raw, vraw;
  const CloneKey *rkeys[CLONE_CHIPS_MAX_KEYS];
  char err[CLONE_CHIPS_ERR_LEN];
  int rev = 7, rc;
  int result[CLONE_CHIPS_MAX_KEYS];
  int32_t actual[CLONE_CHIPS_MAX_KEYS];
  for (size_t i = 0; i < n_raw; i++) rkeys[i] = raws[i].key;
  if (cfg_clone_fs_build_probe(NULL, 0, &plan, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (dry_run) {
    dry_header(c, "set");
    printf("The FPGA revision is assumed to be 7 and every register $00\n");
    dry_print("Session: probe (diag mode, identifier check, revision)", &plan, c->base);
    if (fs_check_pairs(types, n_type, raws, n_raw, rev) != 0) return CFG_CLONE_EXIT_REFUSED;
    for (size_t i = 0; i < n_type; i++) {
      rc = type_step(c, &types[i], 1);
      if (rc != CFG_CLONE_EXIT_OK) return rc;
    }
    cfg_clone_assumed_raw(CHIP_FPGASID, &raw);
    for (int s = 1; s <= 2; s++) {
      char title[96];
      int touched = 0;
      for (size_t i = 0; i < n_raw; i++) if (fs_pair_sids(&raws[i], rev) & (1 << (s - 1))) touched = 1;
      if (!touched) continue;
      if (cfg_clone_fs_build_read(s, rkeys, n_raw, &plan, err, sizeof err) != 0 ||
          cfg_clone_fs_build_write(s, raws, n_raw, &raw, &wplan, err, sizeof err) != 0) {
        printf("--clone-set: %s\n", err);
        return CFG_CLONE_EXIT_REFUSED;
      }
      snprintf(title, sizeof title, "Session: read the config registers of SID %d", s);
      dry_print(title, &plan, c->base);
      snprintf(title, sizeof title, "Session: guard, write and verify SID %d", s);
      dry_print(title, &wplan, c->base);
    }
    return CFG_CLONE_EXIT_OK;
  }
  rc = session_run(c, &plan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
    printf("Chip read failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  rev = raw.val[0x03];
  if (fs_check_pairs(types, n_type, raws, n_raw, rev) != 0) return CFG_CLONE_EXIT_REFUSED;
  for (size_t i = 0; i < n_type; i++) {
    rc = type_step(c, &types[i], 0);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  memset(&vraw, 0, sizeof vraw);
  for (int s = 1; s <= 2; s++) {
    int touched = 0;
    for (size_t i = 0; i < n_raw; i++) if (fs_pair_sids(&raws[i], rev) & (1 << (s - 1))) touched = 1;
    if (!touched) continue;
    if (cfg_clone_fs_build_read(s, rkeys, n_raw, &plan, err, sizeof err) != 0) {
      /* Only write only keys: nothing to read */
      memset(&raw, 0, sizeof raw);
    } else {
      rc = session_run(c, &plan, &res);
      if (rc != CFG_CLONE_EXIT_OK) return rc;
      if (cfg_clone_plan_raw(&plan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
        printf("Chip read failed: %s\n", err);
        return CFG_CLONE_EXIT_FAIL;
      }
    }
    if (cfg_clone_fs_build_write(s, raws, n_raw, &raw, &wplan, err, sizeof err) != 0) {
      printf("--clone-set: %s\n", err);
      return CFG_CLONE_EXIT_REFUSED;
    }
    rc = session_run(c, &wplan, &res);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
    if (cfg_clone_plan_raw_add(&wplan, 1, res.reads, res.n_reads, &vraw, err, sizeof err) != 0) {
      printf("Chip verify failed: %s\n", err);
      return CFG_CLONE_EXIT_FAIL;
    }
  }
  if (n_raw == 0) return CFG_CLONE_EXIT_OK;
  if (cfg_clone_verify_raw(&vraw, raws, n_raw, result, actual, err, sizeof err) != 0) {
    printf("Chip verify failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  return print_verify(raws, n_raw, result, actual, 0) ? CFG_CLONE_EXIT_FAIL : CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Set keys of a TESID: type steps, then one write session for the
 * filter and alt- keys. Nothing is read back, every key is unverified.
 *
 * @return: CFG_CLONE_EXIT_OK or the exit code, text is printed
 */
static int te_set(CloneCtx *c, int dry_run, const CloneSetPair *types, size_t n_type,
                  const CloneSetPair *raws, size_t n_raw)
{
  CloneChipPlan wplan;
  CloneBusResult res;
  CloneRaw raw;
  char err[CLONE_CHIPS_ERR_LEN];
  int result[CLONE_CHIPS_MAX_KEYS];
  int32_t actual[CLONE_CHIPS_MAX_KEYS];
  size_t n_alt = 0;
  int rc;
  if (cfg_clone_te_build_write(raws, n_raw, &wplan, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  for (size_t i = 0; i < n_raw; i++) if (raws[i].key->access == CLONE_ACC_TE_WAVE) n_alt++;
  if (dry_run) {
    dry_header(c, "set");
    for (size_t i = 0; i < n_type; i++) {
      rc = type_step(c, &types[i], 1);
      if (rc != CFG_CLONE_EXIT_OK) return rc;
    }
    if (n_raw > 0) dry_print("Session: write, the chip has no readback", &wplan, c->base);
    if (n_alt > 0 && n_alt < 4) printf("alt- keys not given are sent as off\n");
    return CFG_CLONE_EXIT_OK;
  }
  for (size_t i = 0; i < n_type; i++) {
    rc = type_step(c, &types[i], 0);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  if (n_raw == 0) return CFG_CLONE_EXIT_OK;
  rc = session_run(c, &wplan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (n_alt > 0 && n_alt < 4) printf("alt- keys not given were sent as off\n");
  /* Every TESID key is write only: no read is needed to mark them unverified */
  memset(&raw, 0, sizeof raw);
  if (cfg_clone_verify_raw(&raw, raws, n_raw, result, actual, err, sizeof err) != 0) {
    printf("Chip verify failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  return print_verify(raws, n_raw, result, actual, 0) ? CFG_CLONE_EXIT_FAIL : CFG_CLONE_EXIT_OK;
}

static int cfg_clone_setkeys(USBSIDitf us, int socket, int sid, int given, int dry_run, char **args, int n_args)
{
  CloneCtx c;
  CloneSetPair pairs[CLONE_CHIPS_MAX_KEYS];
  CloneSetPair types[CLONE_CHIPS_MAX_KEYS];
  CloneSetPair raw_pairs[CLONE_CHIPS_MAX_KEYS];
  const CloneKey *raw_keys[CLONE_CHIPS_MAX_KEYS];
  size_t n_raw = 0, n_type = 0;
  CloneChipPlan rplan, wplan;
  CloneBusResult res;
  CloneRaw raw;
  char err[CLONE_CHIPS_ERR_LEN];
  int rc;
  if (n_args <= 0) {
    printf("--clone-set requires: S N KEY=VALUE [KEY=VALUE ...]\n");
    return CFG_CLONE_EXIT_REFUSED;
  }
  if (n_args > CLONE_CHIPS_MAX_KEYS) {
    printf("--clone-set: more than %d keys\n", CLONE_CHIPS_MAX_KEYS);
    return CFG_CLONE_EXIT_REFUSED;
  }
  rc = ctx_open(&c, "--clone-set", us, socket, sid, given, dry_run);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  /* Every pair is checked before anything is sent */
  for (int i = 0; i < n_args; i++) {
    if (cfg_clone_parse_pair(c.chip, args[i], &pairs[i], err, sizeof err) != 0) {
      printf("--clone-set: %s\n", err);
      return CFG_CLONE_EXIT_REFUSED;
    }
  }
  if (cfg_clone_check_pairs(pairs, (size_t)n_args, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  for (int i = 0; i < n_args; i++) {
    if (pairs[i].key->flags & CLONE_KEYF_TYPE) {
      types[n_type++] = pairs[i];
    } else {
      raw_pairs[n_raw] = pairs[i];
      raw_keys[n_raw] = pairs[i].key;
      n_raw++;
    }
  }
  /* Two type keys that change the same SID cannot both apply */
  for (size_t i = 0; i < n_type; i++) {
    for (size_t j = i + 1; j < n_type; j++) {
      if (cfg_clone_key_type_sid(types[i].key) == cfg_clone_key_type_sid(types[j].key)) {
        printf("--clone-set: keys '%s' and '%s' change the same SID\n", types[i].key->name, types[j].key->name);
        return CFG_CLONE_EXIT_REFUSED;
      }
    }
  }
  /* A type step needs a value that can be routed, also in a live run */
  for (size_t i = 0; i < n_type; i++) {
    uint8_t t, v;
    /* SKPico SID 2 values depend on firmware line,
     * sk_set checks them after the profile read */
    if (c.chip == CHIP_SKPICO && cfg_clone_key_type_sid(types[i].key) == 2) continue;
    if (c.chip != CHIP_SIDEMU && cfg_clone_route_type(types[i].key, types[i].value, -1, &t, &v, err, sizeof err) != 0) {
      printf("--clone-set: %s\n", err);
      return CFG_CLONE_EXIT_REFUSED;
    }
  }
  if (c.chip == CHIP_ARM2SID && !dry_run) {
    rc = arm_cs2_gate(c.us, c.opt, c.socket, c.sid);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  if (c.chip == CHIP_SKPICO) return sk_set(&c, dry_run, types, n_type, raw_pairs, n_raw);
  if (c.chip == CHIP_FPGASID) return fs_set(&c, dry_run, types, n_type, raw_pairs, n_raw);
  if (c.chip == CHIP_TESID) return te_set(&c, dry_run, types, n_type, raw_pairs, n_raw);
  /* Raw plans are built from an assumed or read image, a refusal sends nothing */
  if (dry_run) {
    dry_header(&c, "set");
    for (size_t i = 0; i < n_type; i++) {
      rc = type_step(&c, &types[i], 1);
      if (rc != CFG_CLONE_EXIT_OK) return rc;
    }
    if (n_raw > 0) {
      cfg_clone_assumed_raw(c.chip, &raw);
      printf("All current register values are assumed $00 in the plans below\n");
      if (cfg_clone_build_read(c.chip, raw_keys, n_raw, &rplan, err, sizeof err) != 0 ||
          cfg_clone_build_write(c.chip, raw_pairs, n_raw, &raw, &wplan, err, sizeof err) != 0) {
        printf("--clone-set: %s\n", err);
        return CFG_CLONE_EXIT_REFUSED;
      }
      dry_print("Session 1: read the current values", &rplan, c.base);
      dry_print("Session 2: guard, write and verify", &wplan, c.base);
    }
    return CFG_CLONE_EXIT_OK;
  }
  /* Type goes first, raw keys follow in fresh sessions */
  for (size_t i = 0; i < n_type; i++) {
    rc = type_step(&c, &types[i], 0);
    if (rc != CFG_CLONE_EXIT_OK) return rc;
  }
  if (n_raw == 0) return CFG_CLONE_EXIT_OK;
  /* Session 1: current values */
  if (cfg_clone_build_read(c.chip, raw_keys, n_raw, &rplan, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_REFUSED;
  }
  rc = session_run(&c, &rplan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  if (cfg_clone_plan_raw(&rplan, 0, res.reads, res.n_reads, &raw, err, sizeof err) != 0) {
    printf("Chip read failed: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  /* Session 2: guard, write, verify */
  if (cfg_clone_build_write(c.chip, raw_pairs, n_raw, &raw, &wplan, err, sizeof err) != 0) {
    printf("--clone-set: %s\n", err);
    return CFG_CLONE_EXIT_FAIL;
  }
  rc = session_run(&c, &wplan, &res);
  if (rc != CFG_CLONE_EXIT_OK) return rc;
  {
    int result[CLONE_CHIPS_MAX_KEYS];
    int32_t actual[CLONE_CHIPS_MAX_KEYS];
    if (cfg_clone_verify_write(&wplan, raw_pairs, n_raw, res.reads, res.n_reads, result, actual, err, sizeof err) != 0) {
      printf("Chip verify failed: %s\n", err);
      return CFG_CLONE_EXIT_FAIL;
    }
    return print_verify(raw_pairs, n_raw, result, actual, 0) ? CFG_CLONE_EXIT_FAIL : CFG_CLONE_EXIT_OK;
  }
}

static int cfg_clone_keys_print(const char *name)
{
  static char text[32768];
  uint8_t chip = 0;
  if (name != NULL) {
    if (cfg_clone_chip_from_name(name, &chip) != 0) {
      printf("--clone-keys: unknown chip '%s', use pdsid, armsid, arm2sid, skpico, sidemu, fpgasid, backsid or tesid\n", name);
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (!cfg_clone_chip_supported(chip)) {
      printf("%s has no keys in this version\n", cfg_clone_chip_cli_name(chip));
      return CFG_CLONE_EXIT_OK;
    }
  }
  cfg_clone_format_keys(text, sizeof text, chip);
  fputs(text, stdout);
  printf("\nA number is the index of a name. Type keys change the SID type of the chip and the board config together,\n"
         "SKPico sid2-type none and pseudo stereo on U64 firmware change the chip profile only.\n");
  return CFG_CLONE_EXIT_OK;
}

/**
 * @brief: Print what a dry run of --clone-set-type or --clone-sync would send.
 *
 */
static void dry_command(const char *what)
{
  printf("Dry run: %s\nNothing is sent\n", what);
}

int cfg_clone_offline(int argc, char **argv, int *exit_code)
{
  int has_keys = 0, has_dry = 0, has_chip = 0, has_getset = 0, has_cmd = 0;
  for (int i = 1; i < argc; i++) {
    if (argv[i] == NULL || argv[i][0] != '-') continue;
    if (!cfg_clone_is_opt(argv[i]) || !strcmp(argv[i], "--clone-caps")) return 0;
    if (!strcmp(argv[i], "--clone-keys")) has_keys = 1;
    else if (!strcmp(argv[i], "--clone-dry-run")) has_dry = 1;
    else if (!strcmp(argv[i], "--clone-chip")) has_chip = 1;
    else if (!strcmp(argv[i], "--clone-get") || !strcmp(argv[i], "--clone-set")) has_getset = 1;
    else has_cmd = 1;  /* --clone-set-type, --clone-sync */
  }
  if (!has_keys && !has_dry) return 0;
  /* Anything that sends needs a board,
   * a dry run of a get or set needs the chip name */
  if ((has_getset || has_cmd) && !has_dry) return 0;
  if (has_getset && !has_chip) return 0;
  for (int i = 1; i < argc; i++) {
    if (argv[i] == NULL || argv[i][0] != '-') continue;
    int rc = cfg_clone_opt(NULL, argc, argv, &i);
    if (rc != CFG_CLONE_EXIT_OK) {
      *exit_code = rc;
      return 1;
    }
  }
  return 1;
}

int cfg_clone_opt(USBSIDitf us, int argc, char **argv, int *idx)
{
  int i = *idx;
  int rc;
  if (!strcmp(argv[i], "--clone-caps")) {
    int socket = 0, sid = 0;
    if (has_value(argc, argv, i + 1)) {
      if (cfg_clone_parse_slot(argv[i + 1], &socket) != 0) {
        printf("--clone-caps: socket must be 1 or 2, got '%s'\n", argv[i + 1]);
        *idx = i + 1;
        return CFG_CLONE_EXIT_REFUSED;
      }
      i++;
      if (has_value(argc, argv, i + 1)) {
        if (cfg_clone_parse_slot(argv[i + 1], &sid) != 0) {
          printf("--clone-caps: SID must be 1 or 2, got '%s'\n", argv[i + 1]);
          *idx = i + 1;
          return CFG_CLONE_EXIT_REFUSED;
        }
        i++;
      }
    }
    *idx = i;
    return cfg_clone_caps(us, socket, sid);
  }
  if (!strcmp(argv[i], "--clone-set-type")) {
    int socket = 0, sid = 0, vrc;
    uint8_t type = 0, variant = 0;
    if (i + 3 >= argc) {
      printf("--clone-set-type requires: SOCKET SID TYPE [VARIANT], for example: --clone-set-type 1 1 8580\n");
      *idx = argc - 1;
      return CFG_CLONE_EXIT_REFUSED;
    }
    *idx = i + 3;
    if (cfg_clone_parse_slot(argv[i + 1], &socket) != 0) {
      printf("--clone-set-type: socket must be 1 or 2, got '%s'\n", argv[i + 1]);
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (cfg_clone_parse_slot(argv[i + 2], &sid) != 0) {
      printf("--clone-set-type: SID must be 1 or 2, got '%s'\n", argv[i + 2]);
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (cfg_clone_parse_type(argv[i + 3], &type) != 0) {
      printf("--clone-set-type: type must be 6581, 8580 or fmopl (or 3, 2, 4), got '%s'\n", argv[i + 3]);
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (has_value(argc, argv, i + 4)) {
      *idx = i + 4;
      vrc = cfg_clone_parse_variant(argv[i + 4], type, &variant);
      if (vrc == -2) {
        printf("--clone-set-type: variant '%s' does not exist for %s\n", argv[i + 4], cfg_clone_type_name(type));
        return CFG_CLONE_EXIT_REFUSED;
      }
      if (vrc != 0) {
        printf("--clone-set-type: variant must be 0 to %d or digiboost, r2, r3, r4, r4ar, r5, custom1, custom2, custom3, got '%s'\n",
               CFG_CLONE_VARIANT_MAX, argv[i + 4]);
        return CFG_CLONE_EXIT_REFUSED;
      }
    }
    if (argv_has(argc, argv, "--clone-dry-run")) {
      char what[160];
      snprintf(what, sizeof what, "CLONE_SET_SIDTYPE socket %d SID %d type %s variant %u (frame D2 5C %02X %02X %02X %02X)",
               socket, sid, cfg_clone_type_name(type), variant, socket, sid, type, variant);
      dry_command(what);
      if (cfg_clone_model_is_custom(variant, NULL))
        printf("A live run on a SIDEmu reads the custom model flags first and refuses another core\n");
      return CFG_CLONE_EXIT_OK;
    }
    rc = cfg_clone_set_type(us, socket, sid, type, variant);
    return rc;
  }
  if (!strcmp(argv[i], "--clone-sync")) {
    uint8_t mask = 0;
    if (has_value(argc, argv, i + 1)) {
      i++;
      *idx = i;
      if (cfg_clone_parse_mask(argv[i], &mask) != 0) {
        printf("--clone-sync: mask must be 0 to 3 (bit 0 socket 1, bit 1 socket 2, 0 = both), got '%s'\n", argv[i]);
        return CFG_CLONE_EXIT_REFUSED;
      }
    }
    if (argv_has(argc, argv, "--clone-dry-run")) {
      char what[160];
      snprintf(what, sizeof what, "CLONE_SYNC mask %u (frame D2 5D %02X 00 00 00), saves the chips and the board config",
               mask, mask);
      dry_command(what);
      return CFG_CLONE_EXIT_OK;
    }
    return cfg_clone_sync(us, mask);
  }
  if (!strcmp(argv[i], "--clone-keys")) {
    const char *name = NULL;
    if (has_value(argc, argv, i + 1)) {
      name = argv[i + 1];
      *idx = i + 1;
    }
    return cfg_clone_keys_print(name);
  }
  if (!strcmp(argv[i], "--clone-dry-run")) return CFG_CLONE_EXIT_OK;  /* Modifier, read from argv by the others */
  if (!strcmp(argv[i], "--clone-chip")) {
    if (has_value(argc, argv, i + 1)) *idx = i + 1;
    return (arg_chip(argc, argv) == -2) ? CFG_CLONE_EXIT_REFUSED : CFG_CLONE_EXIT_OK;
  }
  if (!strcmp(argv[i], "--clone-get") || !strcmp(argv[i], "--clone-set")) {
    int is_get = !strcmp(argv[i], "--clone-get");
    int socket = 0, sid = 0, given, j;
    if (i + 2 >= argc) {
      printf("%s requires: SOCKET SID %s\n", argv[i], is_get ? "[KEY ...|all]" : "KEY=VALUE [KEY=VALUE ...]");
      *idx = argc - 1;
      return CFG_CLONE_EXIT_REFUSED;
    }
    *idx = i + 2;
    if (cfg_clone_parse_slot(argv[i + 1], &socket) != 0) {
      printf("%s: socket must be 1 or 2, got '%s'\n", argv[i], argv[i + 1]);
      return CFG_CLONE_EXIT_REFUSED;
    }
    if (cfg_clone_parse_slot(argv[i + 2], &sid) != 0) {
      printf("%s: SID must be 1 or 2, got '%s'\n", argv[i], argv[i + 2]);
      return CFG_CLONE_EXIT_REFUSED;
    }
    for (j = i + 3; has_value(argc, argv, j); j++) {}
    *idx = j - 1;
    given = arg_chip(argc, argv);
    if (given == -2) return CFG_CLONE_EXIT_REFUSED;
    if (is_get) return cfg_clone_get(us, socket, sid, given, argv_has(argc, argv, "--clone-dry-run"), &argv[i + 3], j - (i + 3));
    return cfg_clone_setkeys(us, socket, sid, given, argv_has(argc, argv, "--clone-dry-run"), &argv[i + 3], j - (i + 3));
  }
  return CFG_CLONE_NOT_OPT;
}
