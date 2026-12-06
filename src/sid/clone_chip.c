/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * clone_chip.c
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

#include <globals.h>
#include <usbsid_constants.h>
#include <config.h>
#include <bus.h>
#include <logging.h>
#include <sid.h>
#include <sid_detection.h>
#include <config_socket.h>
#include <clone_chip.h>
#include <clone_armsid.h>
#include <clone_backsid.h>
#include <clone_fpgasid.h>
#include <clone_pdsid.h>
#include <clone_sidemu.h>
#include <clone_skpico.h>
#include <clone_tesid.h>


/* Number of sockets this layer handles */
#define CLONE_SOCKETS CLONE_MAX_SOCKETS

/* Unused SID slot address */
#define CLONE_NO_ADDR 0xFF


/* Check compile time invariants */
_Static_assert(SID_COUNT <= 8, "SID type mask is 8 bits wide");
_Static_assert(CLONE_VARIANT_MAX <= 7, "variant mask is 8 bits wide");
_Static_assert(CHIP_COUNT <= 16, "chip id must fit the READ_CLONECHIP nibble");
_Static_assert(CLONE_STATUS_COUNT <= 256, "status must fit a reply byte");
_Static_assert(USBSID_CLONE_CAPS_LEN == 8, "CLONE_CAPS reply is 8 bytes");
_Static_assert(USBSID_CLONE_REPLY_LEN == 4, "clone reply is 4 bytes");

/**
 * @brief Clone chips with ops: chip id, ops table
 * @note CHIP_REAL and CHIP_UNKNOWN can never appear in this list, the
 *       static asserts below refuse to compile such an entry
 */
#define CLONE_OPS_LIST(X)            \
  X(CHIP_SKPICO,  clone_ops_skpico)  \
  X(CHIP_ARMSID,  clone_ops_armsid)  \
  X(CHIP_ARM2SID, clone_ops_arm2sid) \
  X(CHIP_FPGASID, clone_ops_fpgasid) \
  X(CHIP_PDSID,   clone_ops_pdsid)   \
  X(CHIP_BACKSID, clone_ops_backsid) \
  X(CHIP_SIDEMU,  clone_ops_sidemu)  \
  X(CHIP_TESID,   clone_ops_tesid)

#define CLONE_OPS_CHECK(id, ops)                                     \
  _Static_assert(((id) != CHIP_REAL) && ((id) != CHIP_UNKNOWN)       \
    && ((id) < CHIP_COUNT), "ops entry " #id " is not a clone chip");
CLONE_OPS_LIST(CLONE_OPS_CHECK)

#define CLONE_OPS_ENTRY(id, ops) [id] = &ops,

/* Ops registry indexed by ChipType, NULL = no capabilities */
static const CloneOps * const clone_ops_table[] = {
  [CHIP_REAL]     = NULL,  /* Real SID, never configurable */
  [CHIP_UNKNOWN]  = NULL,  /* Unknown chip, never configurable */
  [CHIP_REDIPSID] = NULL,  /* No module */
  CLONE_OPS_LIST(CLONE_OPS_ENTRY)
};
_Static_assert((sizeof(clone_ops_table) / sizeof(clone_ops_table[0])) == CHIP_COUNT,
  "ops registry needs one entry per ChipType");

/**
 * @brief Resolved target of a clone request
 */
typedef struct CloneTarget
{
  Socket         *sock;       /* Socket in usbsid_config */
  SIDChip        *slot;       /* SID slot in usbsid_config */
  const CloneOps *ops;        /* Ops of the configured chip */
  ChipType        chiptype;   /* Configured chip type */
  uint8_t         chip_base;  /* Address of the socket's first SID */
  uint8_t         sid_base;   /* Address of the target SID slot */
} CloneTarget;

/**
 * @brief Board config snapshot for the guard before a board config save
 */
typedef struct CloneSnapshot
{
  bool    valid;                                  /* Taken and not used yet */
  bool    mirrored;                               /* Mirrored sockets */
  uint8_t chiptype[CLONE_SOCKETS];                /* Chip type per socket */
  bool    enabled[CLONE_SOCKETS];                 /* Socket enabled */
  bool    dualsid[CLONE_SOCKETS];                 /* Socket dual SID */
  uint8_t addr[CLONE_SOCKETS][CLONE_MAX_SIDS];    /* SID slot addresses */
  uint8_t type[CLONE_SOCKETS][CLONE_MAX_SIDS];    /* SID slot types */
  bool    may_change[CLONE_SOCKETS][CLONE_MAX_SIDS]; /* Type changed by the gate */
} CloneSnapshot;

static CloneSnapshot clone_snap = { .valid = false };

/**
 * @brief SIDKick-pico firmware line of a socket
 */
typedef enum CloneSkpicoLine
{
  CLONE_SKPICO_LINE_UNKNOWN = 0,  /* No version read since the chip type changed */
  CLONE_SKPICO_LINE_REGULAR = 1,  /* Regular C64 firmware line */
  CLONE_SKPICO_LINE_U64     = 2,  /* Ultimate64 firmware line, version byte 11 'U' */
} CloneSkpicoLine;

/**
 * @brief Firmware line per socket from the last SIDKick-pico version read
 * @note Valid while socket chip type equals the stored chip type
 */
typedef struct CloneSkpicoCache
{
  uint8_t chiptype;  /* Socket chip type at the version read */
  uint8_t line;      /* CloneSkpicoLine */
} CloneSkpicoCache;

static CloneSkpicoCache clone_skpico_cache[CLONE_SOCKETS];


/**
 * @brief Return the config socket for a socket index
 *
 * @param uint8_t socket 0 or 1
 * @return Socket * NULL when out of range
 */
static Socket *clone_socket(uint8_t socket)
{
  switch (socket) {
    case 0:  return &usbsid_config.socketOne;
    case 1:  return &usbsid_config.socketTwo;
    default: return NULL;
  }
}

/**
 * @brief Return the config SID slot of a socket
 *
 * @param Socket *sock
 * @param uint8_t sid_idx 0 or 1
 * @return SIDChip * NULL when out of range
 */
static SIDChip *clone_slot(Socket *sock, uint8_t sid_idx)
{
  if (sock == NULL) return NULL;
  switch (sid_idx) {
    case 0:  return &sock->sid1;
    case 1:  return &sock->sid2;
    default: return NULL;
  }
}

/**
 * @brief Check whether a SID type is a type a clone can be set to
 *
 * @param SIDType type
 * @return true for SID_6581, SID_8580 and SID_FMOPL
 */
static bool clone_type_settable(SIDType type)
{
  return ((type == SID_6581) || (type == SID_8580) || (type == SID_FMOPL));
}

/**
 * @brief Check whether a chip type value is a real or unknown chip
 *
 * @param uint8_t chiptype
 * @return true for CHIP_REAL, CHIP_UNKNOWN and out of range values
 */
static bool clone_chip_refused(uint8_t chiptype)
{
  return ((chiptype >= CHIP_COUNT) || (chiptype == CHIP_REAL) || (chiptype == CHIP_UNKNOWN));
}

/**
 * @brief Look up the ops of a chip type
 *
 * @param ChipType chip
 * @return const CloneOps * NULL for real, unknown, out of range and
 *         chips without a module
 */
const CloneOps *clone_ops_for(ChipType chip)
{
  if (clone_chip_refused((uint8_t)chip)) return NULL;
  const CloneOps *ops = clone_ops_table[chip];
  if (ops == NULL) return NULL;
  if (ops->chip != chip) {
    usERR("Clone ops table mismatch: entry %d holds chip %d\n", (int)chip, (int)ops->chip);
    return NULL;
  }
  return ops;
}

/**
 * @brief Check a variant against the capability variant masks
 *
 * @param const CloneCaps *caps
 * @param SIDType type
 * @param uint8_t variant
 * @return true when the chip offers this variant for a given type
 */
bool clone_variant_allowed(const CloneCaps *caps, SIDType type, uint8_t variant)
{
  if ((caps == NULL) || (variant > CLONE_VARIANT_MAX)) return false;
  uint8_t mask;
  switch (type) {
    case SID_8580:  mask = caps->variants_8580;  break;
    case SID_6581:  mask = caps->variants_6581;  break;
    case SID_FMOPL: mask = caps->variants_fmopl; break;
    default:        return false;
  }
  return ((mask & CLONE_VARIANT_BIT(variant)) != 0);
}

/**
 * @brief Return first SID address of the socket owning a slot address
 *
 * @param uint8_t sid_base address of any SID slot
 * @return uint8_t first SID address, 0xFF when no enabled socket owns it
 */
uint8_t clone_chip_base(uint8_t sid_base)
{
  if (sid_base == CLONE_NO_ADDR) return CLONE_NO_ADDR;
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    if (!sock->enabled) continue;
    if ((sock->sid1.addr == sid_base)
        || (sock->dualsid && (sock->sid2.addr == sid_base))) {
      return sock->sid1.addr;
    }
  }
  return CLONE_NO_ADDR;
}

/**
 * @brief Store the SIDKick-pico firmware line read at a first SID address
 * @note RAM only, no bus access. Skips an address that no enabled
 *       SIDKick-pico socket owns as its first SID.
 *
 * @param uint8_t chip_base first SID address of the chip
 * @param bool is_u64 true on Ultimate64 firmware
 */
void clone_skpico_line_store(uint8_t chip_base, bool is_u64)
{
  if (chip_base == CLONE_NO_ADDR) return;
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    if (!sock->enabled || (sock->chiptype != CHIP_SKPICO) || (sock->sid1.addr != chip_base)) continue;
    clone_skpico_cache[s].chiptype = sock->chiptype;
    clone_skpico_cache[s].line = (uint8_t)(is_u64 ? CLONE_SKPICO_LINE_U64 : CLONE_SKPICO_LINE_REGULAR);
  }
  return;
}

/**
 * @brief Check dual SID setting of the SIDKick-pico socket at an address
 * @note RAM only, no bus access. Matches an enabled SIDKick-pico socket
 *       that owns the address as its first SID.
 *
 * @param uint8_t chip_base first SID address of the chip
 * @return true when that socket has dual SID on
 */
bool clone_skpico_dualsid(uint8_t chip_base)
{
  if (chip_base == CLONE_NO_ADDR) return false;
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    if (!sock->enabled || (sock->chiptype != CHIP_SKPICO) || (sock->sid1.addr != chip_base)) continue;
    return sock->dualsid;
  }
  return false;
}

/**
 * @brief Return the cached SIDKick-pico firmware line of a socket
 * @note Clears the entry when socket chip type differs from chip
 *       type at version read, no bus access
 *
 * @param uint8_t socket 0 or 1
 * @return CloneSkpicoLine CLONE_SKPICO_LINE_UNKNOWN for other chips
 */
static CloneSkpicoLine clone_skpico_line(uint8_t socket)
{
  Socket *sock = clone_socket(socket);
  if (sock == NULL) return CLONE_SKPICO_LINE_UNKNOWN;
  CloneSkpicoCache *c = &clone_skpico_cache[socket];
  if ((sock->chiptype != CHIP_SKPICO) || (c->chiptype != sock->chiptype)) {
    c->chiptype = sock->chiptype;
    c->line = (uint8_t)CLONE_SKPICO_LINE_UNKNOWN;
  }
  return (CloneSkpicoLine)c->line;
}

/**
 * @brief Resolve and check the target of any clone chip access
 * @note Entry check of every public wrapper, refuses real and unknown chips
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param CloneTarget *t filled on CLONE_OK
 * @return CloneStatus
 */
static CloneStatus clone_target(uint8_t socket, uint8_t sid_idx, CloneTarget *t)
{
  Socket *sock = clone_socket(socket);
  SIDChip *slot = clone_slot(sock, sid_idx);
  if ((sock == NULL) || (slot == NULL)) {
    usERR("Clone refused: socket %u SID %u out of range\n", socket, sid_idx);
    return CLONE_ERR_ARGS;
  }
  uint8_t chiptype = sock->chiptype;
  if (clone_chip_refused(chiptype)) {
    usERR("Clone refused: socket %u holds chip %u (real, unknown or invalid)\n", socket, chiptype);
    return CLONE_ERR_NOT_CLONE;
  }
  const CloneOps *ops = clone_ops_for((ChipType)chiptype);
  if (ops == NULL) {
    usERR("Clone refused: socket %u chip %s has no module\n", socket, chip_type_name((ChipType)chiptype));
    return CLONE_ERR_NOT_CLONE;
  }
  if (usbsid_config.mirrored) {
    usERR("Clone refused: mirrored sockets share the bus\n");
    return CLONE_ERR_UNSUPPORTED;
  }
  if (!sock->enabled) {
    usERR("Clone refused: socket %u disabled\n", socket);
    return CLONE_ERR_NO_SOCKET;
  }
  if ((sid_idx > 0) && !sock->dualsid) {
    usERR("Clone refused: socket %u has no second SID\n", socket);
    return CLONE_ERR_NO_SOCKET;
  }
  if ((sock->sid1.addr == CLONE_NO_ADDR) || (slot->addr == CLONE_NO_ADDR) || (slot->type == SID_NA)) {
    usERR("Clone refused: socket %u SID %u slot unused (addr $%02x type %u)\n",
      socket, sid_idx, slot->addr, slot->type);
    return CLONE_ERR_NO_SOCKET;
  }
  t->sock = sock;
  t->slot = slot;
  t->ops = ops;
  t->chiptype = (ChipType)chiptype;
  t->chip_base = sock->sid1.addr;
  t->sid_base = slot->addr;
  return CLONE_OK;
}

/**
 * @brief Check a request against the chip capabilities
 *
 * @param const CloneOps *ops
 * @param uint8_t sid_idx
 * @param SIDType type
 * @param uint8_t variant
 * @return CloneStatus
 */
static CloneStatus clone_caps_check(const CloneOps *ops, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  const CloneCaps *caps = &ops->caps;
  if ((sid_idx >= CLONE_MAX_SIDS) || !(caps->sid_mask & CLONE_SID_BIT(sid_idx))) {
    usERR("Clone refused: %s has no SID %u\n", ops->name, sid_idx);
    return CLONE_ERR_UNSUPPORTED;
  }
  if (!clone_type_settable(type) || !(caps->types[sid_idx] & CLONE_TYPE_BIT(type))) {
    usERR("Clone refused: %s SID %u cannot be type %u\n", ops->name, sid_idx, (unsigned)type);
    return CLONE_ERR_UNSUPPORTED;
  }
  if (!clone_variant_allowed(caps, type, variant)) {
    usERR("Clone refused: %s has no variant %u for type %u\n", ops->name, variant, (unsigned)type);
    return CLONE_ERR_UNSUPPORTED;
  }
  return CLONE_OK;
}

/**
 * @brief Set the SID type of a clone SID through its module
 * @note Re-checks the configured chip type, a module is never reached
 *       for a real or unknown chip
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param SIDType type
 * @param uint8_t variant
 * @return CloneStatus
 */
CloneStatus clone_ops_set_type(uint8_t socket, uint8_t sid_idx, SIDType type, uint8_t variant)
{
  CloneTarget t;
  CloneStatus st = clone_target(socket, sid_idx, &t);
  if (st != CLONE_OK) return st;
  st = clone_caps_check(t.ops, sid_idx, type, variant);
  if (st != CLONE_OK) return st;
  if (t.ops->set_type == NULL) {
    usERR("Clone refused: %s has no type set\n", t.ops->name);
    return CLONE_ERR_UNSUPPORTED;
  }
  bus_heavy_op_begin();
  st = t.ops->set_type(t.sid_base, sid_idx, type, variant);
  bus_heavy_op_end();
  return st;
}

/**
 * @brief Read the SID type a clone SID reports through its module
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t *variant may be NULL
 * @return SIDType SID_UNKNOWN when refused, unsupported or failed, SID_NA
 *         when the chip answered and its SID holds no SID type
 */
SIDType clone_ops_read_type(uint8_t socket, uint8_t sid_idx, uint8_t *variant)
{
  if (variant != NULL) *variant = CLONE_VARIANT_DEFAULT;
  CloneTarget t;
  if (clone_target(socket, sid_idx, &t) != CLONE_OK) return SID_UNKNOWN;
  if (t.ops->read_type == NULL) return SID_UNKNOWN;
  bus_heavy_op_begin();
  SIDType type = t.ops->read_type(t.sid_base, sid_idx, variant);
  bus_heavy_op_end();
  return type;
}

/**
 * @brief Run chip save sequence of the clone in a socket
 *
 * @param uint8_t socket 0 or 1
 * @return CloneStatus
 */
CloneStatus clone_ops_save(uint8_t socket)
{
  CloneTarget t;
  CloneStatus st = clone_target(socket, 0, &t);
  if (st != CLONE_OK) return st;
  if (t.ops->save == NULL) {
    usERR("Clone refused: %s has no save sequence\n", t.ops->name);
    return CLONE_ERR_UNSUPPORTED;
  }
  bus_heavy_op_begin();
  st = t.ops->save(t.chip_base);
  bus_heavy_op_end();
  return st;
}

/**
 * @brief Read raw config bytes from a clone SID
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t offset
 * @param uint8_t *buf
 * @param uint8_t len
 * @return CloneStatus
 */
CloneStatus clone_ops_raw_read(uint8_t socket, uint8_t sid_idx, uint8_t offset, uint8_t *buf, uint8_t len)
{
  if ((buf == NULL) || (len == 0)) return CLONE_ERR_ARGS;
  CloneTarget t;
  CloneStatus st = clone_target(socket, sid_idx, &t);
  if (st != CLONE_OK) return st;
  if (t.ops->raw_read == NULL) return CLONE_ERR_UNSUPPORTED;
  bus_heavy_op_begin();
  st = t.ops->raw_read(t.sid_base, offset, buf, len);
  bus_heavy_op_end();
  return st;
}

/**
 * @brief Write raw config bytes to a clone SID
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t offset
 * @param const uint8_t *buf
 * @param uint8_t len
 * @return CloneStatus
 */
CloneStatus clone_ops_raw_write(uint8_t socket, uint8_t sid_idx, uint8_t offset, const uint8_t *buf, uint8_t len)
{
  if ((buf == NULL) || (len == 0)) return CLONE_ERR_ARGS;
  CloneTarget t;
  CloneStatus st = clone_target(socket, sid_idx, &t);
  if (st != CLONE_OK) return st;
  if (t.ops->raw_write == NULL) return CLONE_ERR_UNSUPPORTED;
  bus_heavy_op_begin();
  st = t.ops->raw_write(t.sid_base, offset, buf, len);
  bus_heavy_op_end();
  return st;
}

/**
 * @brief Read SID type from the chip, module first, detection second
 *
 * @param uint8_t socket
 * @param const CloneTarget *t
 * @param uint8_t sid_idx
 * @param uint8_t *variant set to 0 when the chip reports none
 * @return SIDType
 */
static SIDType clone_readback(uint8_t socket, const CloneTarget *t, uint8_t sid_idx, uint8_t *variant)
{
  *variant = CLONE_VARIANT_DEFAULT;
  if (t->ops->read_type != NULL) {
    return clone_ops_read_type(socket, sid_idx, variant);
  }
  return detect_sidtype_by_chip(t->sid_base, sid_idx, (uint8_t)t->chiptype);
}

/**
 * @brief Take a board config snapshot for clone_guard_before_save()
 */
static void clone_snapshot_take(void)
{
  clone_snap.mirrored = usbsid_config.mirrored;
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    clone_snap.chiptype[s] = sock->chiptype;
    clone_snap.enabled[s] = sock->enabled;
    clone_snap.dualsid[s] = sock->dualsid;
    for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
      SIDChip *slot = clone_slot(sock, i);
      clone_snap.addr[s][i] = slot->addr;
      clone_snap.type[s][i] = slot->type;
      clone_snap.may_change[s][i] = false;
    }
  }
  clone_snap.valid = true;
  return;
}

/**
 * @brief Mark a SID slot as changed by gate in the snapshot
 * @note Only a clone socket with ops is ever marked
 *
 * @param uint8_t socket
 * @param uint8_t sid_idx
 */
static void clone_snapshot_allow(uint8_t socket, uint8_t sid_idx)
{
  if (!clone_snap.valid || (socket >= CLONE_SOCKETS) || (sid_idx >= CLONE_MAX_SIDS)) return;
  if (clone_ops_for((ChipType)clone_snap.chiptype[socket]) == NULL) return;
  clone_snap.may_change[socket][sid_idx] = true;
  return;
}

/**
 * @brief Load the last saved board config from flash
 *
 * @return const Config * NULL when flash holds no valid saved config
 */
static const Config *clone_flash_config(void)
{
  static Config saved;
  load_config(&saved);
  return ((saved.magic == MAGIC_SMOKE) ? &saved : NULL);
}

/**
 * @brief Check that flash holds the RAM board config after a save
 * @note Compares the save id, chip types and SID slot addresses
 *       and types. A refused save or a failed flash write leaves the
 *       previous save id in flash.
 *
 * @return true when the saved config matches RAM
 */
static bool clone_save_verified(void)
{
  const Config *saved = clone_flash_config();
  if ((saved == NULL) || (saved->config_saveid != usbsid_config.config_saveid)) return false;
  const Socket *flash_socks[CLONE_SOCKETS] = { &saved->socketOne, &saved->socketTwo };
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    const Socket *ram = clone_socket(s);
    const Socket *fl = flash_socks[s];
    if (ram->chiptype != fl->chiptype) return false;
    if ((ram->sid1.addr != fl->sid1.addr) || (ram->sid1.type != fl->sid1.type)) return false;
    if ((ram->sid2.addr != fl->sid2.addr) || (ram->sid2.type != fl->sid2.type)) return false;
  }
  return true;
}

/**
 * @brief Read chip types and SID types of the last saved board config
 *
 * @param uint8_t chiptype[2] chip type per socket
 * @param uint8_t type[2][2] SID type per socket and SID slot
 * @return true when flash holds a valid saved config
 */
bool clone_saved_types(uint8_t chiptype[CLONE_MAX_SOCKETS], uint8_t type[CLONE_MAX_SOCKETS][CLONE_MAX_SIDS])
{
  const Config *saved = clone_flash_config();
  if (saved == NULL) return false;
  const Socket *socks[CLONE_SOCKETS] = { &saved->socketOne, &saved->socketTwo };
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    chiptype[s] = socks[s]->chiptype;
    type[s][0] = socks[s]->sid1.type;
    type[s][1] = socks[s]->sid2.type;
  }
  return true;
}

/**
 * @brief Compare RAM board config with the saved board config
 * @note A board save after a clone change writes the whole config. Refuse
 *       it while RAM holds an unsaved chip type, or an unsaved SID type on
 *       a real or unknown socket: such a save could raise a socket voltage
 *       on the following boot without confirmation.
 *
 * @return CloneStatus CLONE_OK, CLONE_ERR_BUSY on unsaved changes
 */
static CloneStatus clone_saved_check(void)
{
  uint8_t chip[CLONE_SOCKETS];
  uint8_t type[CLONE_SOCKETS][CLONE_MAX_SIDS];
  if (!clone_saved_types(chip, type)) {
    usERR("Clone save refused: no valid saved board config\n");
    return CLONE_ERR_BUSY;
  }
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    if (sock->chiptype != chip[s]) {
      usERR("Clone save refused: socket %u chip type %u differs from saved %u, save or confirm first\n",
        s, sock->chiptype, chip[s]);
      return CLONE_ERR_BUSY;
    }
    if (!clone_chip_refused(sock->chiptype)) continue;
    for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
      SIDChip *slot = clone_slot(sock, i);
      if (slot->type != type[s][i]) {
        usERR("Clone save refused: socket %u SID %u type %u differs from saved %u, save or confirm first\n",
          s, i, slot->type, type[s][i]);
        return CLONE_ERR_BUSY;
      }
    }
  }
  return CLONE_OK;
}

/**
 * @brief Compare board config with its snapshot and the saved config
 *
 * @return CloneStatus CLONE_OK when only gate changes on clone sockets differ
 */
static CloneStatus clone_guard_check(void)
{
  if (usbsid_config.need_confirmation || config_unacknowledged()) {
    usERR("Clone save refused: config awaits confirmation\n");
    return CLONE_ERR_BUSY;
  }
  if (usbsid_config.mirrored != clone_snap.mirrored) {
    usERR("Clone save refused: socket mode changed\n");
    return CLONE_ERR_NOT_CLONE;
  }
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    if ((sock->chiptype != clone_snap.chiptype[s])
        || ((bool)sock->enabled != clone_snap.enabled[s])
        || ((bool)sock->dualsid != clone_snap.dualsid[s])) {
      usERR("Clone save refused: socket %u layout changed\n", s);
      return CLONE_ERR_NOT_CLONE;
    }
    bool is_clone = (clone_ops_for((ChipType)sock->chiptype) != NULL);
    for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
      SIDChip *slot = clone_slot(sock, i);
      if (slot->addr != clone_snap.addr[s][i]) {
        usERR("Clone save refused: socket %u SID %u address changed\n", s, i);
        return CLONE_ERR_NOT_CLONE;
      }
      if (slot->type == clone_snap.type[s][i]) continue;
      if (!is_clone || !clone_snap.may_change[s][i]) {
        usERR("Clone save refused: socket %u SID %u type changed outside the gate (chip %u)\n",
          s, i, sock->chiptype);
        return CLONE_ERR_NOT_CLONE;
      }
    }
  }
  return clone_saved_check();
}

/**
 * @brief Guard and save the board config after a clone change
 * @note Refuses unless the gate snapshot is valid and every socket
 *       matches it: a real or unknown socket keeps its SID types, chip
 *       types, enable, dual SID and addresses stay as they were, and RAM
 *       holds no unsaved chip type or real and unknown SID type. Saves
 *       without reboot and without re-applying the config. Each snapshot
 *       allows one save. Reads the flash copy back after saving.
 *
 * @return CloneStatus CLONE_ERR_IO when flash does not hold the saved config
 */
CloneStatus clone_guard_before_save(void)
{
  if (!clone_snap.valid) {
    usERR("Clone save refused: no gate snapshot\n");
    return CLONE_ERR_ARGS;
  }
  CloneStatus st = clone_guard_check();
  clone_snap.valid = false;
  if (st != CLONE_OK) return st;
  usSOCK("Clone change: saving board config\n");
  save_config_ext();
  if (!clone_save_verified()) {
    usERR("Clone save failed: flash does not hold the board config\n");
    return CLONE_ERR_IO;
  }
  return CLONE_OK;
}

/**
 * @brief Check that an FMOpl request keeps a single FMOpl route
 * @note The board routes FMOpl to one SID number only, see
 *       verify_fmopl_sidno(). Refuses before any bus access.
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param SIDType type requested type
 * @return CloneStatus
 */
static CloneStatus clone_fmopl_check(uint8_t socket, uint8_t sid_idx, SIDType type)
{
  if (type != SID_FMOPL) return CLONE_OK;
  SIDChip *target = clone_slot(clone_socket(socket), sid_idx);
  if ((target == NULL) || (target->id >= 4)) {
    usERR("Clone refused: socket %u SID %u has no SID number for FMOpl\n", socket, sid_idx);
    return CLONE_ERR_UNSUPPORTED;
  }
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
      SIDChip *slot = clone_slot(clone_socket(s), i);
      if ((slot == target) || (slot->type != SID_FMOPL) || (slot->addr == CLONE_NO_ADDR)) continue;
      usERR("Clone refused: FMOpl already on socket %u SID %u\n", s, i);
      return CLONE_ERR_UNSUPPORTED;
    }
  }
  return CLONE_OK;
}

/**
 * @brief Mirror a gate SID type change into the running config
 * @note Runtime only: updates runtime SID type and, when FMOpl is
 *       involved, the FMOpl routing. No save, no bus or voltage change.
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t old_type SID type before the change
 * @param SIDType type SID type after the change
 */
static void clone_runtime_sidtype(uint8_t socket, uint8_t sid_idx, uint8_t old_type, SIDType type)
{
  /* Runtime slot order: S1 SID1, S1 SID2, S2 SID1, S2 SID2 */
  cfg.sidtype[(socket * CLONE_MAX_SIDS) + sid_idx] = (uint8_t)type;
  if ((old_type == SID_FMOPL) || (type == SID_FMOPL)) {
    apply_fmopl_config(&cfg);
    usSOCK("Clone FMOpl routing: %s, SID %u\n",
      (cfg.fmopl_enabled ? "on" : "off"), (unsigned)cfg.fmopl_sid);
  }
  return;
}

/**
 * @brief Run the bus part of a request: re-probe, set and verify
 * @note Runs inside bus_heavy_op_begin()/_end()
 *
 * @param uint8_t socket
 * @param uint8_t sid_idx
 * @param const CloneTarget *t
 * @param SIDType type
 * @param uint8_t variant
 * @param bool skip_equal leave chip alone when it already reports the type
 * @param CloneResult *res variant filled on CLONE_OK
 * @param bool *verified false when the chip cannot read back this change
 * @return CloneStatus
 */
static CloneStatus clone_apply_bus(uint8_t socket, uint8_t sid_idx, const CloneTarget *t,
  SIDType type, uint8_t variant, bool skip_equal, CloneResult *res, bool *verified)
{
  /* A blind chip cannot be probed or read back, trust board config */
  if (t->ops->caps.blind) {
    CloneStatus st = clone_ops_set_type(socket, sid_idx, type, variant);
    if (st != CLONE_OK) {
      usERR("Clone %s SID %u type set failed: %d\n", t->ops->name, sid_idx, (int)st);
      return st;
    }
    usWRN("Clone %s SID %u type %u set without probe and readback\n", t->ops->name, sid_idx, (unsigned)type);
    res->variant = variant;
    *verified = false;
    return CLONE_OK;
  }

  /* Re-probe chip at the socket's first SID */
  ChipType probe = detect_chiptype_at(t->chip_base);
  if (probe != t->chiptype) {
    usERR("Clone refused: socket %u probe found chip %d, config holds %s\n",
      socket, (int)probe, chip_type_name(t->chiptype));
    return CLONE_ERR_PROBE_MISMATCH;
  }
  /* Let the chip settle after probing, same wait as detect_all() */
  sleep_ms(100);

  /* Remember what the chip runs before changing it */
  uint8_t prev_variant = CLONE_VARIANT_DEFAULT;
  SIDType prev = clone_readback(socket, t, sid_idx, &prev_variant);
  bool fm_blind = ((type == SID_FMOPL) && (t->ops->read_type == NULL) && t->ops->caps.fm_unverifiable);
  if ((prev == SID_UNKNOWN) && !fm_blind) {
    usERR("Clone refused: %s SID %u gives no type readback\n", t->ops->name, sid_idx);
    return CLONE_ERR_UNSUPPORTED;
  }
  /* SID_NA: the chip answered without a SID type, only a raw restore puts it back */
  if ((prev == SID_NA) && (t->ops->restore == NULL)) {
    usERR("Clone refused: %s SID %u reports no SID type and has no restore\n", t->ops->name, sid_idx);
    return CLONE_ERR_UNSUPPORTED;
  }
  bool prev_from_chip = clone_type_settable(prev);
  if (!prev_from_chip && (prev != SID_NA)) {
    prev = (SIDType)t->slot->type;
    prev_variant = CLONE_VARIANT_DEFAULT;
  }
  if (skip_equal && prev_from_chip && (prev == type) && (variant == CLONE_VARIANT_DEFAULT)) {
    usSOCK("Clone %s SID %u already reports type %u\n", t->ops->name, sid_idx, (unsigned)type);
    res->variant = prev_variant;
    *verified = true;
    return CLONE_OK;
  }

  /* Change chip, the board config stays untouched */
  CloneStatus st = clone_ops_set_type(socket, sid_idx, type, variant);
  if (st != CLONE_OK) {
    usERR("Clone %s SID %u type set failed: %d\n", t->ops->name, sid_idx, (int)st);
    /* A module with restore wrote nothing on failure, leave the chip alone */
    if ((t->ops->restore == NULL) && clone_type_settable(prev)
        && (clone_ops_set_type(socket, sid_idx, prev, prev_variant) != CLONE_OK)) {
      usERR("Clone %s SID %u restore of type %u failed\n", t->ops->name, sid_idx, (unsigned)prev);
    }
    return st;
  }

  /* Accept FMOpl without readback only when the module declares it */
  if (fm_blind) {
    usWRN("Clone %s SID %u FMOpl set without readback\n", t->ops->name, sid_idx);
    res->variant = variant;
    *verified = false;
    return CLONE_OK;
  }

  /* Verify with the chip's own answer */
  uint8_t rb_variant = CLONE_VARIANT_DEFAULT;
  SIDType rb = clone_readback(socket, t, sid_idx, &rb_variant);
  bool has_variant = (t->ops->read_type != NULL);
  bool match = ((rb == type)
    && ((variant == CLONE_VARIANT_DEFAULT) || !has_variant || (rb_variant == variant)));
  if (!match) {
    usERR("Clone %s SID %u verify failed: read type %u variant %u, want %u variant %u\n",
      t->ops->name, sid_idx, (unsigned)rb, rb_variant, (unsigned)type, variant);
    if (t->ops->restore != NULL) {
      /* Raw restore of the byte this set_type changed, none and pseudo stereo included */
      if (t->ops->restore(t->sid_base, sid_idx) != CLONE_OK) {
        usERR("Clone %s SID %u restore of the previous config failed\n", t->ops->name, sid_idx);
      }
    } else if (clone_type_settable(prev) && (clone_ops_set_type(socket, sid_idx, prev, prev_variant) != CLONE_OK)) {
      usERR("Clone %s SID %u restore of type %u failed\n", t->ops->name, sid_idx, (unsigned)prev);
    }
    return CLONE_ERR_VERIFY;
  }
  res->variant = (has_variant ? rb_variant : variant);
  *verified = true;
  return CLONE_OK;
}

/**
 * @brief Apply one SID type to one clone SID, steps 1 to 7 of the gate
 * @note Caller takes its snapshot first and handles the board save
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param SIDType type
 * @param uint8_t variant
 * @param bool skip_equal leave chip alone when it already reports the type
 * @param bool will_save caller saves the board config afterwards
 * @param CloneResult *res
 * @param bool *verified
 * @param const CloneOps **ops_out ops of the chip on CLONE_OK
 * @return CloneStatus
 */
static CloneStatus clone_apply_one(uint8_t socket, uint8_t sid_idx, SIDType type, uint8_t variant,
  bool skip_equal, bool will_save, CloneResult *res, bool *verified, const CloneOps **ops_out)
{
  *verified = false;

  /* 1: check arguments */
  if ((socket >= CLONE_SOCKETS) || (sid_idx >= CLONE_MAX_SIDS)
      || !clone_type_settable(type) || (variant > CLONE_VARIANT_MAX)) {
    usERR("Clone refused: bad arguments socket %u SID %u type %u variant %u\n",
      socket, sid_idx, (unsigned)type, variant);
    return CLONE_ERR_ARGS;
  }

  /* 2: require a configured known clone with ops */
  if (usbsid_config.need_confirmation || config_unacknowledged()) {
    usERR("Clone refused: config awaits confirmation\n");
    return CLONE_ERR_BUSY;
  }
  if (get_reset_state() || get_paused_state()) {
    usERR("Clone refused: SIDs in reset or paused\n");
    return CLONE_ERR_BUSY;
  }
  CloneTarget t;
  CloneStatus st = clone_target(socket, sid_idx, &t);
  if (st != CLONE_OK) return st;
  st = clone_fmopl_check(socket, sid_idx, type);
  if (st != CLONE_OK) return st;

  /* 3: check capabilities */
  st = clone_caps_check(t.ops, sid_idx, type, variant);
  if (st != CLONE_OK) return st;
  /* Cached Ultimate64 line refuses FMOpl before any bus access, set_type
   * refuses it again when the cache holds no line */
  if ((type == SID_FMOPL) && (clone_skpico_line(socket) == CLONE_SKPICO_LINE_U64)) {
    usERR("Clone refused: %s socket %u SID %u: FMOpl is not available on Ultimate64 firmware\n",
      t.ops->name, socket, sid_idx);
    return CLONE_ERR_UNSUPPORTED;
  }
  if (t.ops->set_type == NULL) {
    usERR("Clone refused: %s has no type set\n", t.ops->name);
    return CLONE_ERR_UNSUPPORTED;
  }
  if ((variant != CLONE_VARIANT_DEFAULT) && (t.ops->read_type == NULL)) {
    usERR("Clone refused: %s cannot read back variant %u\n", t.ops->name, variant);
    return CLONE_ERR_UNSUPPORTED;
  }
  /* Refuse before chip changes when the board save would be refused */
  if (will_save || (t.ops->caps.persist == CLONE_PERSIST_AUTO)) {
    st = clone_saved_check();
    if (st != CLONE_OK) return st;
  }

  /* 4 to 6: re-probe, set and verify on the bus */
  if (bus_heavy_op_active()) {
    usERR("Clone refused: bus busy\n");
    return CLONE_ERR_BUSY;
  }
  usSOCK("Clone %s socket %u SID %u: request type %u variant %u\n",
    t.ops->name, socket, sid_idx, (unsigned)type, variant);
  bus_heavy_op_begin();
  st = clone_apply_bus(socket, sid_idx, &t, type, variant, skip_equal, res, verified);
  /* Realign bus pipeline after the probe and config sequences */
  bus_drain();
  bus_resync();
  bus_heavy_op_end();
  if (st != CLONE_OK) return st;

  /* 7: update the RAM board config SID type, nothing else */
  uint8_t old_type = t.slot->type;
  t.slot->type = (uint8_t)type;
  clone_runtime_sidtype(socket, sid_idx, old_type, type);
  clone_snapshot_allow(socket, sid_idx);
  res->type = type;
  *ops_out = t.ops;
  usSOCK("Clone %s socket %u SID %u: type %u applied\n", t.ops->name, socket, sid_idx, (unsigned)type);
  return CLONE_OK;
}

/**
 * @brief Gate for every clone SID type change
 *
 * Steps, each failure logs, returns its own status and changes nothing:
 *  1. Validate socket, SID index, type and variant range.
 *  2. Refuse unless the configured chip is a known clone with ops,
 *     socket is enabled, slot is in use and SID 2 has dual SID.
 *     Refuse while config awaits confirmation, SIDs are in reset
 *     or paused, and FMOpl when another SID holds the FMOpl route.
 *  3. Check type, SID index and variant against the capabilities. Refuse
 *     FMOpl on a SIDKick-pico with cached Ultimate64 firmware. For
 *     CLONE_PERSIST_AUTO chips refuse when the board save would be refused.
 *  4. Re-probe chip at the socket's first SID address. A blind module
 *     skips 4 to 6: set_type only, reported as unverified.
 *  5. Remember running chip type, then call the module type set.
 *     A failed readback refuses. SID_NA (chip answered, SID holds no
 *     SID type) passes only for a module with restore.
 *  6. Verify with the chip readback. On mismatch a module with restore
 *     puts back its raw config, other modules get the previous type.
 *     A failed set_type of a module with restore leaves the chip alone.
 *     FMOpl without readback passes only when the module declares it
 *     unverifiable, with persisted = false and no board save.
 *  7. Update SID type in RAM board config and the running config,
 *     FMOpl routing included.
 *  8. CLONE_PERSIST_AUTO only: save the board config through
 *     clone_guard_before_save().
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_in_socket 0 or 1
 * @param SIDType type SID_6581, SID_8580 or SID_FMOPL
 * @param uint8_t variant CloneVariant value, 0 = chip default
 * @param CloneResult *out may be NULL
 * @return CloneStatus
 */
CloneStatus clone_request_sidtype(uint8_t socket, uint8_t sid_in_socket, SIDType type, uint8_t variant, CloneResult *out)
{
  CloneResult res = {
    .status = CLONE_ERR_ARGS,
    .type = SID_UNKNOWN,
    .variant = CLONE_VARIANT_DEFAULT,
    .persisted = false,
  };
  SIDChip *slot = clone_slot(clone_socket(socket), sid_in_socket);
  if (slot != NULL) res.type = (SIDType)slot->type;

  clone_snapshot_take();
  bool verified = false;
  const CloneOps *ops = NULL;
  CloneStatus st = clone_apply_one(socket, sid_in_socket, type, variant, false, false, &res, &verified, &ops);

  /* 8: save board config only for chips that stored the change */
  if ((st == CLONE_OK) && verified && (ops != NULL) && (ops->caps.persist == CLONE_PERSIST_AUTO)) {
    st = clone_guard_before_save();
    if (st == CLONE_OK) {
      res.persisted = true;
    } else {
      usERR("Clone %s socket %u SID %u: chip stored type %u, board save refused\n",
        ops->name, socket, sid_in_socket, (unsigned)type);
    }
  }
  clone_snap.valid = false;

  res.status = st;
  if (out != NULL) *out = res;
  return st;
}

/**
 * @brief Push the board config SID types of one socket to its clone chip
 *
 * Runs gate checks and steps 1 to 7 per SID with its configured type
 * and chip default variant, leaves a SID alone that already reports
 * its type, runs chip save sequence once for CLONE_PERSIST_EXPLICIT
 * chips and saves the board config through clone_guard_before_save()
 * when at least one SID succeeded. Every SID reports CLONE_ERR_BUSY
 * before any chip change while RAM holds an unsaved chip type or an
 * unsaved real or unknown SID type.
 * A failed chip save reports CLONE_ERR_IO, a failed board save its guard
 * status, for every SID that passed gate. Chip save status wins.
 * An absent second SID reports CLONE_ERR_NO_SOCKET and does not count as
 * failure.
 *
 * @param uint8_t socket 0 or 1
 * @param CloneResult out[2] per SID result, may be NULL
 * @return CloneStatus CLONE_OK or the first failure
 */
CloneStatus clone_sync_socket(uint8_t socket, CloneResult out[CLONE_MAX_SIDS])
{
  CloneResult res[CLONE_MAX_SIDS];
  Socket *sock = clone_socket(socket);
  for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
    SIDChip *slot = clone_slot(sock, i);
    res[i].status = CLONE_ERR_NO_SOCKET;
    res[i].type = ((slot != NULL) ? (SIDType)slot->type : SID_UNKNOWN);
    res[i].variant = CLONE_VARIANT_DEFAULT;
    res[i].persisted = false;
  }
  if (sock == NULL) {
    usERR("Clone sync refused: socket %u out of range\n", socket);
    res[0].status = res[1].status = CLONE_ERR_ARGS;
    if (out != NULL) { out[0] = res[0]; out[1] = res[1]; }
    return CLONE_ERR_ARGS;
  }

  clone_snapshot_take();
  CloneStatus first = CLONE_OK;
  bool any_ok = false;
  const CloneOps *ops = NULL;
  for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
    if ((i > 0) && !sock->dualsid) continue;
    SIDChip *slot = clone_slot(sock, i);
    SIDType want = (SIDType)slot->type;
    if (want == SID_NA) continue; /* Absent slot keeps CLONE_ERR_NO_SOCKET */
    CloneStatus st;
    if (!clone_type_settable(want)) {
      usERR("Clone sync: socket %u SID %u config type %u cannot be pushed\n", socket, i, (unsigned)want);
      st = CLONE_ERR_ARGS;
    } else {
      bool verified = false;
      const CloneOps *sid_ops = NULL;
      st = clone_apply_one(socket, i, want, CLONE_VARIANT_DEFAULT, true, true, &res[i], &verified, &sid_ops);
      if (st == CLONE_OK) {
        any_ok = true;
        ops = sid_ops;
      }
    }
    res[i].status = st;
    if ((st != CLONE_OK) && (first == CLONE_OK)) first = st;
  }

  /* Run the chip save once for chips that need an explicit save */
  bool chip_stored = false;
  CloneStatus save_st = CLONE_OK;
  if (any_ok && (ops != NULL)) {
    if (ops->caps.persist == CLONE_PERSIST_EXPLICIT) {
      bus_heavy_op_begin();
      CloneStatus st = clone_ops_save(socket);
      /* Realign bus pipeline after the save sequence */
      bus_drain();
      bus_resync();
      bus_heavy_op_end();
      if (st == CLONE_OK) {
        chip_stored = true;
      } else {
        usERR("Clone sync: %s socket %u chip save failed: %d\n", ops->name, socket, (int)st);
        /* Report a chip save failure as IO, never as an absent slot */
        save_st = CLONE_ERR_IO;
      }
    } else {
      chip_stored = (ops->caps.persist == CLONE_PERSIST_AUTO);
    }
  }

  /* Save board config through the guard */
  if (any_ok) {
    CloneStatus st = clone_guard_before_save();
    if (st != CLONE_OK) {
      usERR("Clone sync: socket %u board save refused: %d\n", socket, (int)st);
      if (save_st == CLONE_OK) save_st = st;
    } else if (chip_stored) {
      for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
        if (res[i].status == CLONE_OK) res[i].persisted = true;
      }
    }
  }
  clone_snap.valid = false;

  /* A failed save fails every SID that passed, absent SIDs keep their status */
  if (save_st != CLONE_OK) {
    for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
      if (res[i].status == CLONE_OK) res[i].status = save_st;
    }
    if (first == CLONE_OK) first = save_st;
  }

  if (out != NULL) { out[0] = res[0]; out[1] = res[1]; }
  return first;
}

/**
 * @brief Send board config SID types to blind clone chips
 * @note A blind chip cannot be probed or read back and loses its type
 *       at power off, board config is its only source. Runs at boot and
 *       on config apply, no gate, no snapshot and no save.
 */
void clone_push_blind_types(void)
{
  for (uint8_t s = 0; s < CLONE_SOCKETS; s++) {
    Socket *sock = clone_socket(s);
    const CloneOps *ops = clone_ops_for((ChipType)sock->chiptype);
    if (!sock->enabled || (ops == NULL) || !ops->caps.blind) continue;
    for (uint8_t i = 0; i < CLONE_MAX_SIDS; i++) {
      if ((i > 0) && !sock->dualsid) continue;
      if (!(ops->caps.sid_mask & CLONE_SID_BIT(i))) continue;
      SIDType type = (SIDType)clone_slot(sock, i)->type;
      if (!clone_type_settable(type)) continue;
      CloneStatus st = clone_ops_set_type(s, i, type, CLONE_VARIANT_DEFAULT);
      if (st != CLONE_OK) {
        usERR("Clone %s socket %u SID %u: type %u not pushed: %d\n", ops->name, s, i, (unsigned)type, (int)st);
      }
    }
  }
  return;
}

/**
 * @brief Fill the CLONE_CAPS reply for one SID of a socket
 * @note Reads board config, capability table and the cached
 *       SIDKick-pico firmware line only, no bus access. A socket with
 *       Ultimate64 firmware gets CLONE_CAPF_SKPICO_U64 and no FMOpl.
 *
 * @param uint8_t socket 0 or 1
 * @param uint8_t sid_idx 0 or 1
 * @param uint8_t reply[8] CLONE_CAPS reply layout from usbsid_protocol.h
 * @return CloneStatus
 */
CloneStatus clone_get_caps(uint8_t socket, uint8_t sid_idx, uint8_t reply[USBSID_CLONE_CAPS_LEN])
{
  if (reply == NULL) return CLONE_ERR_ARGS;
  for (int i = 0; i < USBSID_CLONE_CAPS_LEN; i++) reply[i] = 0;
  Socket *sock = clone_socket(socket);
  if ((sock == NULL) || (sid_idx >= CLONE_MAX_SIDS)) {
    reply[6] = CLONE_ERR_ARGS;
    return CLONE_ERR_ARGS;
  }
  bool skpico_u64 = (clone_skpico_line(socket) == CLONE_SKPICO_LINE_U64);
  reply[0] = sock->chiptype;
  const CloneOps *ops = clone_ops_for((ChipType)sock->chiptype);
  if (ops == NULL) {
    reply[6] = CLONE_ERR_NOT_CLONE;
    return CLONE_ERR_NOT_CLONE;
  }
  const CloneCaps *caps = &ops->caps;
  bool sid_ok = ((caps->sid_mask & CLONE_SID_BIT(sid_idx)) != 0);
  uint8_t flags = 0;
  if (sid_ok)                  flags |= CLONE_CAPF_SID_OK;
  if (caps->fm_per_sid)        flags |= CLONE_CAPF_FM_PER_SID;
  if (caps->fm_unverifiable)   flags |= CLONE_CAPF_FM_NOVERIFY;
  if (ops->set_type != NULL)   flags |= CLONE_CAPF_SET_TYPE;
  if (ops->read_type != NULL)  flags |= CLONE_CAPF_READ_TYPE;
  if (ops->save != NULL)       flags |= CLONE_CAPF_SAVE;
  if ((ops->raw_read != NULL) && (ops->raw_write != NULL)) flags |= CLONE_CAPF_RAW;
  if (skpico_u64)              flags |= CLONE_CAPF_SKPICO_U64;
  reply[1] = (sid_ok ? caps->types[sid_idx] : 0);
  reply[2] = caps->variants_8580;
  reply[3] = caps->variants_6581;
  reply[4] = (uint8_t)caps->persist;
  reply[5] = flags;
  reply[6] = CLONE_OK;
  reply[7] = caps->variants_fmopl;
  if (skpico_u64) {
    /* FMOpl on Ultimate64 firmware needs wiring the board lacks */
    reply[1] &= (uint8_t)~CLONE_TYPE_BIT(SID_FMOPL);
    reply[7] = 0;
  }
  return CLONE_OK;
}
