/*
 * USBSID-Pico is a RPi Pico/PicoW (RP2040) & Pico2/Pico2W (RP2350) based board
 * for interfacing one or two MOS SID chips and/or hardware SID emulators over
 * (WEB)USB with your computer, phone or ASID supporting player
 *
 * net_wifi.c
 * WiFi network interface implementation: cyw43/lwIP lifecycle, the NSD TCP
 * listener and the UDP discovery responder.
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
#include <net_wifi.h>
#include <nsd.h>
#include <config.h>
#include <gpio_defs.h>
#include <bus.h>
#include <logging.h>
#include <string.h>
#include <stdio.h>

#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip/pbuf.h"
#include "lwip/ip4_addr.h"
#include "lwip/dhcp.h"
#if NSD_DEBUG_STATS
#include "lwip/stats.h"
#include "lwip/memp.h"
#endif

#ifndef NSD_DEFAULT_PORT
#define NSD_DEFAULT_PORT 6581
#endif

/* Temporary credential source, until flash-persisted NetConfig calls
 * net_wifi_set_credentials() after loading the stored config. */
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD ""
#endif

#define NSD_DISCOVERY_MAGIC     "SidDevice"
#define NSD_DISCOVERY_MAGIC_LEN 9

/* Station connect state machine. Connecting is non-blocking
 * (cyw43_arch_wifi_connect_async() + per-tick cyw43_tcpip_link_status()
 * polling from net_wifi_update(), see its own comment for why). */
typedef enum {
  WSTATE_DOWN = 0,     /* No credentials, or link permanently failed */
  WSTATE_CONNECTING,   /* cyw43_wifi_join() issued, waiting for link status */
  WSTATE_CONNECTED,
} wifi_state_t;

static wifi_state_t wifi_state = WSTATE_DOWN;
static char wifi_ssid[33] = WIFI_SSID;
static char wifi_psk[64]  = WIFI_PASSWORD;
static char wifi_hostname[24] = "USBSID-Pico";
static uint64_t next_connect_attempt_ms = 0;
static uint64_t connect_deadline_ms = 0;
static int connect_last_status = -1; /* sentinel, no real CYW43_LINK_* value is negative */
#define WIFI_RECONNECT_BACKOFF_MS 5000
#define WIFI_CONNECT_TIMEOUT_MS   30000

static struct tcp_pcb *nsd_listen_pcb = NULL;
static struct tcp_pcb *nsd_client_pcb = NULL;
static struct udp_pcb *discovery_pcb = NULL;
static nsd_transport_t tcp_transport;

/* Listener port bookkeeping. tcp_bind() fails with ERR_USE while an
 * accepted or TIME_WAIT pcb holds the port (SO_REUSE 0): retry from
 * net_wifi_update() until it binds. */
static uint16_t nsd_listen_port = 0;      /* Port nsd_listen_pcb is bound to, 0 = closed */
static uint16_t nsd_listen_want = 0;      /* Requested listener port, 0 = listener off */
static uint16_t nsd_listen_fail_port = 0; /* Last port a bind failure was logged for */
static uint64_t nsd_listen_retry_ms = 0;
#define NSD_LISTEN_RETRY_MS 1000

/* ==================== NSD-over-TCP transport ==================== */

static void tcp_transport_send(void *ctx, const uint8_t *data, uint16_t len)
{
  struct tcp_pcb *pcb = (struct tcp_pcb *)ctx;
  if (!pcb || len == 0) return;
  cyw43_arch_lwip_begin();
  if (tcp_sndbuf(pcb) >= len) {
    err_t err = tcp_write(pcb, data, len, TCP_WRITE_FLAG_COPY);
    if (err == ERR_OK) {
      tcp_output(pcb);
    } else {
      // usWFI("tcp_write failed (%d), %u bytes dropped\n", err, len);
    }
  } else {
    // usWFI("tcp_sndbuf too small (%u < %u), %u bytes dropped\n", tcp_sndbuf(pcb), len, len);
  }
  cyw43_arch_lwip_end();
}

/* Returns tcp_close()'s result. On failure the pcb stays allocated with its
 * callbacks cleared: a caller outside an lwIP callback follows up with
 * tcp_abort(), a caller inside one ignores it (tcp_abort() there would need
 * an ERR_ABRT return). */
static err_t tcp_transport_close_pcb(struct tcp_pcb *pcb)
{
  if (!pcb) return ERR_OK;
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_err(pcb, NULL);
  tcp_sent(pcb, NULL);
  return tcp_close(pcb);
}

static void tcp_transport_close(void *ctx)
{
  struct tcp_pcb *pcb = (struct tcp_pcb *)ctx;
  cyw43_arch_lwip_begin();
  tcp_transport_close_pcb(pcb);
  cyw43_arch_lwip_end();
  if (pcb == nsd_client_pcb) nsd_client_pcb = NULL;
}

static err_t nsd_tcp_recv(void *arg, struct tcp_pcb *tpcb, struct pbuf *p, err_t err)
{
  (void)arg;
  if (p == NULL) {
    /* Remote closed the connection */
    // usWFI("TCP client closed connection\n");
    nsd_session_close();
    tcp_transport_close_pcb(tpcb);
    if (tpcb == nsd_client_pcb) nsd_client_pcb = NULL;
    return ERR_OK;
  }
  if (err != ERR_OK) {
    // usWFI("TCP recv err %d\n", err);
    pbuf_free(p);
    return err;
  }

  // usWFI("TCP recv %u bytes\n", p->tot_len);
  /* Feed pbuf-by-pbuf: nsd_feed() is a byte-stream state machine, there is
   * no need to coalesce a possibly-chained pbuf into one buffer first. */
  for (struct pbuf *q = p; q != NULL; q = q->next) {
    nsd_feed((const uint8_t *)q->payload, q->len);
  }
  tcp_recved(tpcb, p->tot_len);
  pbuf_free(p);
  return ERR_OK;
}

static void nsd_tcp_err(void *arg, err_t err)
{
  (void)arg;
  (void)err;
  // usWFI("TCP connection error %d\n", err);
  /* lwIP has already freed the pcb by the time this callback fires - do
   * not touch it, drop the reference and tear down the session. */
  nsd_session_close();
  nsd_client_pcb = NULL;
}

static err_t nsd_tcp_accept(void *arg, struct tcp_pcb *newpcb, err_t err)
{
  (void)arg;
  if (err != ERR_OK || newpcb == NULL) {
    // usWFI("TCP accept callback err %d\n", err);
    return ERR_VAL;
  }

  // usWFI("TCP connection from %s:%u\n",
  //   ip4addr_ntoa(ip_2_ip4(&newpcb->remote_ip)), newpcb->remote_port);

  tcp_transport.send = tcp_transport_send;
  tcp_transport.close = tcp_transport_close;
  tcp_transport.ctx = newpcb;

  if (!nsd_session_open(&tcp_transport)) {
    /* Single session only - reject and close the second connection
     * without ever feeding it. */
    // usWFI("session already active, rejecting new connection\n");
    static const uint8_t busy_resp[1] = { 2 /* NSD_RESP_ERROR */ };
    tcp_write(newpcb, busy_resp, 1, TCP_WRITE_FLAG_COPY);
    tcp_output(newpcb);
    tcp_arg(newpcb, NULL);
    tcp_close(newpcb);
    return ERR_OK;
  }

  // usWFI("session opened, ready for commands\n");
  nsd_client_pcb = newpcb;
  tcp_nagle_disable(newpcb); /* Mandatory: Nagle adds ~40ms per 1KB packet */
  tcp_arg(newpcb, newpcb);
  tcp_recv(newpcb, nsd_tcp_recv);
  tcp_err(newpcb, nsd_tcp_err);
  return ERR_OK;
}

/**
 * @brief: Open the NSD TCP listener, caller holds the lwIP lock
 *
 * @param uint16_t port TCP port to listen on
 * @return bool true if listening
 */
static bool nsd_tcp_listen_start(uint16_t port)
{
  struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
  if (!pcb) {
    usNSD("tcp_new failed\n");
    return false;
  }
  err_t berr = tcp_bind(pcb, IP_ANY_TYPE, port);
  if (berr != ERR_OK) {
    if (port != nsd_listen_fail_port) { /* Log once per port, not per retry */
      usNSD("tcp_bind on port %u failed (%d), retrying\n", port, berr);
      nsd_listen_fail_port = port;
    }
    tcp_close(pcb);
    return false;
  }
  struct tcp_pcb *listen_pcb = tcp_listen_with_backlog(pcb, 1);
  if (!listen_pcb) {
    usNSD("tcp_listen failed\n");
    tcp_close(pcb);
    return false;
  }
  nsd_listen_pcb = listen_pcb;
  nsd_listen_port = port;
  nsd_listen_fail_port = 0;
  tcp_accept(nsd_listen_pcb, nsd_tcp_accept);
  usNSD("TCP listener up on port %u\n", port);
  return true;
}

/**
 * @brief: Close the NSD TCP listener, caller holds the lwIP lock
 *
 * Leaves an accepted client pcb and its session untouched.
 */
static void nsd_tcp_listen_close(void)
{
  if (!nsd_listen_pcb) return;
  tcp_accept(nsd_listen_pcb, NULL);
  tcp_close(nsd_listen_pcb); /* Always ERR_OK for a LISTEN pcb */
  usNSD("TCP listener on port %u closed\n", nsd_listen_port);
  nsd_listen_pcb = NULL;
  nsd_listen_port = 0;
}

/**
 * @brief: End the TCP NSD client session and abort its pcb
 *
 * Board initiated close (NSD disable, link drop): RST via tcp_abort(), the
 * pcb frees at once. A graceful close leaves the pcb in TIME_WAIT for
 * 2 * TCP_MSL holding the NSD port, tcp_bind() fails ERR_USE (SO_REUSE 0).
 * Callbacks clear before tcp_abort(): no ERR_ABRT nsd_tcp_err() call, no
 * second nsd_session_close(). No-op unless the TCP transport owns the
 * session, a Bluetooth session stays open. Main loop context only, not an
 * lwIP callback.
 */
static void nsd_tcp_client_drop(void)
{
  if (!nsd_client_pcb) return;
  struct tcp_pcb *pcb = nsd_client_pcb;
  nsd_client_pcb = NULL;
  nsd_session_close();
  cyw43_arch_lwip_begin();
  tcp_arg(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_err(pcb, NULL);
  tcp_sent(pcb, NULL);
  tcp_abort(pcb); /* Frees pcb, drop the local copy */
  cyw43_arch_lwip_end();
}

/**
 * @brief: Retry a failed listener bind, rate limited to NSD_LISTEN_RETRY_MS
 *
 */
static void nsd_tcp_listen_service(void)
{
  if (nsd_listen_want == 0 || nsd_listen_pcb) return;
  uint64_t now_ms = time_us_64() / 1000;
  if (now_ms < nsd_listen_retry_ms) return;
  nsd_listen_retry_ms = now_ms + NSD_LISTEN_RETRY_MS;
  cyw43_arch_lwip_begin();
  nsd_tcp_listen_start(nsd_listen_want);
  cyw43_arch_lwip_end();
}

/* ==================== UDP discovery responder ==================== */

static void udp_discovery_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
  (void)arg;
  if (p == NULL) return;

  // usWFI("UDP datagram from %s:%u, %u bytes\n",
  //   ip4addr_ntoa(ip_2_ip4(addr)), port, p->tot_len);

  if (p->tot_len >= NSD_DISCOVERY_MAGIC_LEN) {
    uint8_t magic[NSD_DISCOVERY_MAGIC_LEN];
    pbuf_copy_partial(p, magic, NSD_DISCOVERY_MAGIC_LEN, 0);
    if (memcmp(magic, NSD_DISCOVERY_MAGIC, NSD_DISCOVERY_MAGIC_LEN) == 0) {
      char reply[96];
      int len = snprintf(reply, sizeof(reply), "SidDevice,%s,%s (fw %s)",
        wifi_hostname, us_product, project_version);
      if (len > 0) {
        if (len > (int)sizeof(reply)) len = sizeof(reply);
        struct pbuf *out = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
        if (out) {
          memcpy(out->payload, reply, (size_t)len);
          err_t serr = udp_sendto(pcb, out, addr, port);
          (void)serr;
          // usWFI("discovery reply -> %s:%u (%d)\n",
          //   ip4addr_ntoa(ip_2_ip4(addr)), port, serr);
          pbuf_free(out);
        }
      }
    } else {
      // usWFI("UDP magic mismatch, ignored\n");
    }
  }
  pbuf_free(p);
}

/**
 * @brief: Open the UDP discovery responder, no-op if already open
 *
 * @param uint16_t port UDP port to bind
 */
static void udp_discovery_start(uint16_t port)
{
  if (discovery_pcb) return;
  cyw43_arch_lwip_begin();
  struct udp_pcb *pcb = udp_new();
  if (!pcb) {
    usWFI("udp_new failed\n");
  } else if (udp_bind(pcb, IP_ADDR_ANY, port) != ERR_OK) {
    usWFI("udp_bind on port %u failed\n", port);
    udp_remove(pcb);
  } else {
    udp_recv(pcb, udp_discovery_recv, NULL);
    discovery_pcb = pcb;
    usWFI("UDP discovery responder up on port %u\n", port);
  }
  cyw43_arch_lwip_end();
}

/**
 * @brief: Close the UDP discovery responder, no-op if closed
 *
 */
static void udp_discovery_stop(void)
{
  if (!discovery_pcb) return;
  cyw43_arch_lwip_begin();
  udp_remove(discovery_pcb);
  cyw43_arch_lwip_end();
  discovery_pcb = NULL;
  usWFI("UDP discovery responder closed\n");
}

/* ==================== NSD config apply ==================== */

/**
 * @brief: Listen for NSD clients on port, reopen the listener on change
 *
 * An accepted client session stays open. A failed bind retries from
 * net_wifi_update().
 *
 * @param uint16_t port TCP port, 0 selects NSD_DEFAULT_PORT
 */
void net_wifi_set_nsd_port(uint16_t port)
{
  if (port == 0) port = NSD_DEFAULT_PORT;
  nsd_listen_want = port;
  if (nsd_listen_pcb && nsd_listen_port == port) return;
  cyw43_arch_lwip_begin();
  nsd_tcp_listen_close();
  nsd_tcp_listen_start(port);
  cyw43_arch_lwip_end();
  nsd_listen_retry_ms = time_us_64() / 1000 + NSD_LISTEN_RETRY_MS;
}

/**
 * @brief: Apply nsd_enabled, nsd_port and discovery_enabled live
 *
 * nsd_enabled false closes the listener and ends a TCP NSD session.
 * Discovery always binds NSD_DEFAULT_PORT. Core 0 only.
 *
 * @param const struct NetConfig *cfg network config to apply
 */
void net_wifi_apply_nsd_config(const struct NetConfig *cfg)
{
  if (!cfg) return;
  if (cfg->flags.nsd_enabled) {
    net_wifi_set_nsd_port(cfg->nsd_port);
  } else {
    nsd_listen_want = 0;
    cyw43_arch_lwip_begin();
    nsd_tcp_listen_close();
    cyw43_arch_lwip_end();
    nsd_tcp_client_drop();
  }
  if (cfg->flags.discovery_enabled) {
    udp_discovery_start(NSD_DEFAULT_PORT);
  } else {
    udp_discovery_stop();
  }
}

/* ==================== Station lifecycle ==================== */

static bool wifi_started = false;

/* Station settings change tracking, core 0 only. Dirty: value differs
 * from what last join (or DHCP renew) used. Pending: work for
 * net_wifi_update(), set by net_wifi_apply_station() */
static bool wifi_creds_dirty = false;
static bool wifi_host_dirty = false;
static bool wifi_rejoin_pending = false;
static bool wifi_renew_pending = false;
#define WIFI_REJOIN_SETTLE_MS 1000 /* Leave to join gap, lets disassoc events drain */

/**
 * @brief Finish net bring-up after net_bluetooth.c's setup_bluetooth() has
 *        already brought up cyw43 itself
 *
 * When USE_NET == 1, net_bluetooth.c/setup_bluetooth() calls
 * cyw43_arch_init() (called first in the boot sequence, usbsid.c).
 * This function never calls it.
 * pio.c's setup_vu() likewise skips its own cyw43_arch_init(),
 * meaning the LED GPIO is set in this function instead.
 */
void net_wifi_init(void)
{
  usNFO("\n");
  usWFI("Init WiFi\n");

  /* Starts OFF: the LED tracks actual connection status
   * (net_wifi_update()), not only if the board is powered. */
  cyw43_arch_gpio_put(BUILTIN_LED, false);

  /* cyw43_arch_init()'s cyw43_driver_init()+lwip_init() sequence (CYW43_LWIP=1)
   * desyncs the bus PIO's timing, confirmed on v1.3/v1.5 hardware.
   * This requires a full restart of the BUS for everything to work again */
  restart_bus();

  /* Listener and discovery open from net_wifi_apply_nsd_config() */
  nsd_init();
}

/**
 * @brief Actually power the WiFi radio and bring up station mode
 *
 * Radio power (cyw43_arch_enable_sta_mode()) disrupts SID chip/model
 * detection for as long as it stays powered, confirmed on real hardware.
 * Call only once net_cfg.flags.wifi_enabled is true, never unconditionally.
 */
void net_wifi_start(void)
{
  if (wifi_started) return;
  wifi_started = true;
  wifi_creds_dirty = false; /* First join uses current settings */
  wifi_host_dirty = false;

  cyw43_arch_enable_sta_mode();
  /* Same defensive resync as net_wifi_init(): powering the radio does
   * substantial cyw43 hardware work of its own. */
  restart_bus();

  netif_set_hostname(netif_default, wifi_hostname);

  if (wifi_ssid[0] != '\0') {
    /* Arms net_wifi_update() to connect on its following tick. */
    wifi_state = WSTATE_DOWN;
    next_connect_attempt_ms = 0;
  } else {
    usWFI("no WiFi credentials configured, staying associated-only\n");
  }
}

static uint32_t wifi_auth(void)
{
  return wifi_psk[0] ? CYW43_AUTH_WPA2_AES_PSK : CYW43_AUTH_OPEN;
}

static void wifi_connect_fail(const char *why, int code)
{
  usWFI("WiFi connect failed (%s, %d), retrying in %ums\n", why, code, WIFI_RECONNECT_BACKOFF_MS);
  wifi_state = WSTATE_DOWN;
  next_connect_attempt_ms = time_us_64() / 1000 + WIFI_RECONNECT_BACKOFF_MS;
}

/**
 * @brief Leave AP and arm a join with current credentials, core 0 only
 *
 * Order matters: TCP NSD client first (address release would abort its
 * pcb behind nsd.c), DHCP release second (frees lease, clears stale
 * address), then disassoc. Forced link down keeps link status off a stale
 * UP, DHCP restarts and waits in INIT for following link up. Listener and
 * discovery pcbs bind IP_ANY and stay open. Empty SSID: leave only.
 */
static void wifi_rejoin(void)
{
  struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
  usWFI("WiFi credentials changed, leaving AP\n");
  nsd_tcp_client_drop();
  cyw43_arch_lwip_begin();
  dhcp_release_and_stop(n);
  cyw43_arch_lwip_end();
  int err = cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
  if (err) usWFI("cyw43_wifi_leave returned %d\n", err);
  cyw43_arch_lwip_begin();
  netif_set_link_down(n);
  dhcp_start(n);
  cyw43_arch_lwip_end();
  wifi_state = WSTATE_DOWN;
  connect_last_status = -1;
  next_connect_attempt_ms = time_us_64() / 1000 + WIFI_REJOIN_SETTLE_MS;
}

/**
 * @brief Send changed hostname with a DHCP renew, core 0 only
 *
 * Bound lease only, link and NSD session stay up. Router side name
 * update depends on router.
 */
static void wifi_renew_hostname(void)
{
  struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
  if (wifi_state != WSTATE_CONNECTED) return; /* Following join sends it */
  cyw43_arch_lwip_begin();
  if (dhcp_supplied_address(n)) {
    err_t err = dhcp_renew(n);
    usWFI("hostname changed, DHCP renew (%d)\n", err);
    (void)err;
  }
  cyw43_arch_lwip_end();
}

#if NSD_DEBUG_STATS
#define NSD_DEBUG_PERIOD_MS 1000
/* lwIP counters the stats line reads, lwipopts.h turns them on */
#define NSD_DEBUG_LWIP (LWIP_STATS && TCP_STATS && LINK_STATS && IP_STATS && MEMP_STATS)

/* Core 0 only. Times in microseconds, max fields restart after each print */
static uint64_t nsd_debug_next_ms = 0;   /* 0 = no session at the last tick */
static uint64_t nsd_debug_upd_ret = 0;   /* time_us_64() at the last net_wifi_update() return */
static uint64_t nsd_debug_poll_max = 0;  /* Longest return-to-entry gap of net_wifi_update() */
static uint64_t nsd_debug_upd_max = 0;   /* Longest net_wifi_update() run */
static uint8_t  nsd_debug_nrtx_last = 0; /* nsd_client_pcb->nrtx at the last sample */
static uint32_t nsd_debug_rexmit = 0;    /* nsd_client_pcb retransmits seen */

#if NSD_DEBUG_LWIP
/* lwIP counter values at the last print */
typedef struct {
  STAT_COUNTER tcp_drop, tcp_err, tcp_mem, tcp_chk, tcp_len;
  STAT_COUNTER link_drop, link_mem, ip_drop, pool_err;
} nsd_debug_lwip_t;
static nsd_debug_lwip_t nsd_debug_lw;

/**
 * @brief Read lwIP counters the stats line prints
 *
 * @param s receives counter values
 */
static void nsd_debug_lwip_take(nsd_debug_lwip_t *s)
{
  struct stats_mem *pool = lwip_stats.memp[MEMP_PBUF_POOL];
  s->tcp_drop  = lwip_stats.tcp.drop;
  s->tcp_err   = lwip_stats.tcp.err;
  s->tcp_mem   = lwip_stats.tcp.memerr;
  s->tcp_chk   = lwip_stats.tcp.chkerr;
  s->tcp_len   = lwip_stats.tcp.lenerr;
  s->link_drop = lwip_stats.link.drop;
  s->link_mem  = lwip_stats.link.memerr;
  s->ip_drop   = lwip_stats.ip.drop;
  s->pool_err  = pool ? pool->err : 0;
}

/**
 * @brief Wrap-safe counter delta
 *
 * @param cur counter value
 * @param last counter value at the last print
 * @return unsigned long increase
 */
static unsigned long nsd_debug_delta(STAT_COUNTER cur, STAT_COUNTER last)
{
  return (unsigned long)(STAT_COUNTER)(cur - last);
}
#endif

/**
 * @brief Count retransmits on the NSD client pcb, core 0 only
 *
 * lwIP keeps no retransmit total: sample pcb->nrtx (retransmits of the
 * oldest unacked segment, cleared by an ACK) once per net_wifi_update().
 */
static void nsd_debug_sample_pcb(void)
{
  if (!nsd_client_pcb) {
    nsd_debug_nrtx_last = 0;
    return;
  }
  uint8_t n = nsd_client_pcb->nrtx;
  if (n > nsd_debug_nrtx_last) nsd_debug_rexmit += (uint32_t)(n - nsd_debug_nrtx_last);
  nsd_debug_nrtx_last = n;
}

/**
 * @brief Clear loop and lwIP stats at the first tick of a session
 */
static void nsd_debug_wifi_reset(void)
{
  nsd_debug_poll_max = 0;
  nsd_debug_upd_max = 0;
  nsd_debug_rexmit = 0;
#if NSD_DEBUG_LWIP
  nsd_debug_lwip_take(&nsd_debug_lw);
#endif
}

/**
 * @brief Print the NSD stats line once per NSD_DEBUG_PERIOD_MS while a
 *        session is active, core 0 only
 *
 * The RSSI ioctl blocks, once per line. Appends core 0 loop, lwIP
 * and NSD pcb fields to the nsd.c fields.
 */
static void nsd_debug_tick(void)
{
  if (!nsd_session_is_active()) {
    nsd_debug_next_ms = 0;
    return;
  }
  uint64_t t_ms = time_us_64() / 1000;
  if (nsd_debug_next_ms == 0) {
    nsd_debug_next_ms = t_ms + NSD_DEBUG_PERIOD_MS; /* First line one period after open */
    nsd_debug_wifi_reset();
    return;
  }
  if (t_ms < nsd_debug_next_ms) return;
  nsd_debug_next_ms = t_ms + NSD_DEBUG_PERIOD_MS;

  char extra[256];
  int n = snprintf(extra, sizeof(extra), " pollmax=%lums updmax=%lums",
    (unsigned long)(nsd_debug_poll_max / 1000u), (unsigned long)(nsd_debug_upd_max / 1000u));
  nsd_debug_poll_max = 0;
  nsd_debug_upd_max = 0;
  if (n < 0 || n >= (int)sizeof(extra)) n = (int)sizeof(extra) - 1;

#if NSD_DEBUG_LWIP
  nsd_debug_lwip_t c;
  nsd_debug_lwip_take(&c);
  struct stats_mem *pool = lwip_stats.memp[MEMP_PBUF_POOL];
  int m = snprintf(extra + n, sizeof(extra) - (size_t)n,
    " tcp=%lu/%lu/%lu/%lu/%lu/%lu link=%lu/%lu ip=%lu pool=%lu/%u/%u",
    nsd_debug_delta(c.tcp_drop, nsd_debug_lw.tcp_drop),
    nsd_debug_delta(c.tcp_err, nsd_debug_lw.tcp_err),
    nsd_debug_delta(c.tcp_mem, nsd_debug_lw.tcp_mem),
    (unsigned long)nsd_debug_rexmit,
    nsd_debug_delta(c.tcp_chk, nsd_debug_lw.tcp_chk),
    nsd_debug_delta(c.tcp_len, nsd_debug_lw.tcp_len),
    nsd_debug_delta(c.link_drop, nsd_debug_lw.link_drop),
    nsd_debug_delta(c.link_mem, nsd_debug_lw.link_mem),
    nsd_debug_delta(c.ip_drop, nsd_debug_lw.ip_drop),
    nsd_debug_delta(c.pool_err, nsd_debug_lw.pool_err),
    pool ? (unsigned)pool->max : 0u, pool ? (unsigned)pool->avail : 0u);
  nsd_debug_lw = c;
  if (pool) pool->max = pool->used; /* High-water mark per print window */
#else
  int m = snprintf(extra + n, sizeof(extra) - (size_t)n, " lwip=off rexmit=%lu",
    (unsigned long)nsd_debug_rexmit);
#endif
  nsd_debug_rexmit = 0;
  if (m > 0) n += m;
  if (n >= (int)sizeof(extra)) n = (int)sizeof(extra) - 1;

  int ooseq = 0;
#if TCP_QUEUE_OOSEQ
  ooseq = (nsd_client_pcb && nsd_client_pcb->ooseq) ? 1 : 0;
#endif
  snprintf(extra + n, sizeof(extra) - (size_t)n, " ooseq=%d", ooseq);

  int8_t rssi_dbm = 0;
  bool rssi_ok = net_wifi_get_rssi(&rssi_dbm);
  nsd_debug_print(rssi_dbm, rssi_ok, extra);
}

static void net_wifi_update_run(void);

/**
 * @brief net_wifi_update() with core 0 loop timing for the stats line
 *
 * pollmax: longest time from a return to re-entry: rest of
 * the core 0 loop with cyw43_arch_poll() (usbsid.c), plus loops a bus
 * heavy operation skips. updmax: longest run of the update itself.
 * Stats print runs between the two marks, it counts in neither.
 */
void net_wifi_update(void)
{
  uint64_t t_enter = time_us_64();
  if (nsd_debug_upd_ret != 0 && (t_enter - nsd_debug_upd_ret) > nsd_debug_poll_max) {
    nsd_debug_poll_max = t_enter - nsd_debug_upd_ret;
  }
  net_wifi_update_run();
  uint64_t run = time_us_64() - t_enter;
  if (run > nsd_debug_upd_max) nsd_debug_upd_max = run;
  nsd_debug_sample_pcb();
  if (wifi_started && wifi_state == WSTATE_CONNECTED) nsd_debug_tick();
  nsd_debug_upd_ret = time_us_64();
}
#endif

/**
 * @brief Per-loop update: station (re)connect state machine
 *
 * Runs on whichever core calls cyw43_arch_poll() (usbsid.c's main loop).
 * Retries a failed NSD listener bind, station logic no-op until
 * net_wifi_start() has been called.
 *
 * Non-blocking connect: cyw43_arch_wifi_connect_async() issued once, then
 * WSTATE_CONNECTING polls cyw43_tcpip_link_status() each tick until
 * UP/FAIL/BADAUTH or WIFI_CONNECT_TIMEOUT_MS. A blocking connect call in this function
 * stalls tud_task_ext() long enough to starve USB EP0 and panic TinyUSB's
 * dcd - do not go back to one.
 *
 * Reissuing the join is restricted to CYW43_LINK_NONET, matching
 * pico-sdk's own cyw43_arch_wifi_connect_bssid_until(): reissuing while
 * still in JOIN/NOIP calls cyw43_wifi_join() on top of a handshake the
 * chip is still running, which corrupts its internal state even when the
 * eventual link status reports clean UP. Keep the NONET-only rule if this
 * is ever touched again. */
#if NSD_DEBUG_STATS
static void net_wifi_update_run(void)
#else
void net_wifi_update(void)
#endif
{
  nsd_tcp_listen_service();
  if (!wifi_started) return;   /* Radio never powered - see net_wifi_start() */
  /* Before SSID check: WIFI_FORGET leaves AP with an empty SSID */
  if (wifi_rejoin_pending) {
    wifi_rejoin_pending = false;
    wifi_renew_pending = false;
    wifi_rejoin();
  } else if (wifi_renew_pending) {
    wifi_renew_pending = false;
    wifi_renew_hostname();
  }
  if (wifi_ssid[0] == '\0') return; /* Not configured yet */

  switch (wifi_state) {
    case WSTATE_CONNECTED: {
      int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
      if (link != CYW43_LINK_UP) {
        usWFI("WiFi link dropped\n");
        wifi_state = WSTATE_DOWN;
        next_connect_attempt_ms = time_us_64() / 1000 + WIFI_RECONNECT_BACKOFF_MS;
        /* nsd_session_close() leaves the pcb alone: tear it down as well,
         * else a connection that survives the drop keeps feeding nsd_feed()
         * with no transport to reply on, and the stale pcb leaks once the
         * following client is accepted. Abort, not close: a FIN on a dead link
         * retransmits and holds the NSD port. */
        nsd_tcp_client_drop();
      }
      break;
    }

    case WSTATE_CONNECTING: {
      int status = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);

      if (status == CYW43_LINK_NONET) {
        /* Only case where a reissue is safe - see the function comment. */
        int err = cyw43_arch_wifi_connect_async(wifi_ssid, wifi_psk, wifi_auth());
        if (err) { wifi_connect_fail("rejoin", err); break; }
        wifi_creds_dirty = false;
        wifi_host_dirty = false;
        status = CYW43_LINK_JOIN;
      }

      if (status != connect_last_status) {
        usWFI("WiFi connect status: %d\n", status);
        connect_last_status = status;
      }

      if (status == CYW43_LINK_UP) {
        wifi_state = WSTATE_CONNECTED;
        usWFI("WiFi connected, IP %s\n",
          netif_default ? ip4addr_ntoa(netif_ip4_addr(netif_default)) : "?");
        /* Default PM (PM2 powersave) stops the CYW43439 retrieving
         * AP-buffered frames. Set fresh after every connect - setting it
         * before the join has no effect, the join resets PM state. */
        int pm_err = cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);
        usWFI("cyw43_wifi_pm(CYW43_NONE_PM) returned %d\n", pm_err);
        int8_t rssi_dbm = 0;
        bool rssi_ok = net_wifi_get_rssi(&rssi_dbm);
        usWFI("WiFi RSSI %d dBm (%s)\n", rssi_dbm, rssi_ok ? "valid" : "n/a");
        (void)rssi_dbm;
        (void)rssi_ok;
      } else if (status == CYW43_LINK_BADAUTH) {
        wifi_connect_fail("bad auth", status);
      } else if (status == CYW43_LINK_FAIL) {
        wifi_connect_fail("link fail", status);
      } else if ((time_us_64() / 1000) >= connect_deadline_ms) {
        wifi_connect_fail("timeout", status);
      }
      /* else: still JOIN/NOIP, keep waiting - no reissue, no state change. */
      break;
    }

    case WSTATE_DOWN:
    default:
      if ((time_us_64() / 1000) >= next_connect_attempt_ms) {
        usWFI("connecting to '%s' (%s)\n", wifi_ssid, wifi_psk[0] ? "WPA2" : "open");
        int err = cyw43_arch_wifi_connect_async(wifi_ssid, wifi_psk, wifi_auth());
        if (err) {
          wifi_connect_fail("join", err);
        } else {
          wifi_creds_dirty = false;
          wifi_host_dirty = false;
          wifi_state = WSTATE_CONNECTING;
          connect_last_status = -1;
          connect_deadline_ms = time_us_64() / 1000 + WIFI_CONNECT_TIMEOUT_MS;
        }
      }
      break;
  }
}

bool net_wifi_is_connected(void)
{
  return wifi_state == WSTATE_CONNECTED;
}

/**
 * @brief: Map station state to a WIFI_READ_IP state code
 *
 * @return uint8_t NET_WIFI_CODE_OFF, _DOWN, _CONNECTING or _CONNECTED
 */
uint8_t net_wifi_state_code(void)
{
  if (!wifi_started) return NET_WIFI_CODE_OFF;
  switch (wifi_state) {
    case WSTATE_DOWN:       return NET_WIFI_CODE_DOWN;
    case WSTATE_CONNECTING: return NET_WIFI_CODE_CONNECTING;
    case WSTATE_CONNECTED:  return NET_WIFI_CODE_CONNECTED;
  }
  return NET_WIFI_CODE_DOWN;
}

/**
 * @brief: Copy the station IPv4 address in network order
 *
 * @param uint8_t out[4] receives ip0..ip3, all zero unless connected
 */
void net_wifi_get_ip4(uint8_t out[4])
{
  memset(out, 0, 4);
  if (net_wifi_state_code() != NET_WIFI_CODE_CONNECTED) return;
  if (!netif_default) return;
  const ip4_addr_t *ip = netif_ip4_addr(netif_default);
  out[0] = ip4_addr1(ip);
  out[1] = ip4_addr2(ip);
  out[2] = ip4_addr3(ip);
  out[3] = ip4_addr4(ip);
}

/**
 * @brief: Read station RSSI from the CYW43 chip
 *
 * Issues a blocking CYW43 ioctl on the calling core, same context as
 * cyw43_arch_poll(). Skipped during a bus heavy operation, see bus.h.
 *
 * @param int8_t *out receives RSSI in dBm clamped to int8_t, 0 on failure
 * @return bool true when connected and the ioctl succeeded. Core 0 only
 */
bool net_wifi_get_rssi(int8_t *out)
{
  if (!out) return false;
  *out = 0;
  if (net_wifi_state_code() != NET_WIFI_CODE_CONNECTED) return false;
  if (bus_heavy_op_active()) return false;
  int32_t rssi32 = 0;
  if (cyw43_wifi_get_rssi(&cyw43_state, &rssi32) != 0) return false;
  if (rssi32 < INT8_MIN) rssi32 = INT8_MIN;
  if (rssi32 > INT8_MAX) rssi32 = INT8_MAX;
  *out = (int8_t)rssi32;
  return true;
}

void net_wifi_set_credentials(const char *ssid, const char *psk)
{
  if (!ssid) ssid = "";
  if (!psk) psk = "";
  /* Same length cap as stored copy: an equal truncated value is no change */
  if (strncmp(wifi_ssid, ssid, sizeof(wifi_ssid) - 1) != 0
      || strncmp(wifi_psk, psk, sizeof(wifi_psk) - 1) != 0) {
    wifi_creds_dirty = true;
  }
  strncpy(wifi_ssid, ssid, sizeof(wifi_ssid) - 1);
  wifi_ssid[sizeof(wifi_ssid) - 1] = '\0';
  strncpy(wifi_psk, psk, sizeof(wifi_psk) - 1);
  wifi_psk[sizeof(wifi_psk) - 1] = '\0';
}

/**
 * @brief: Push changed station settings to a started radio, core 0 only
 *
 * Changed SSID or PSK: leave AP, join again with new credentials (empty
 * SSID: leave only). Changed hostname alone: DHCP renew carries it, link
 * stays up. Unchanged settings or radio off: no-op. Work runs from
 * net_wifi_update(), not from caller context.
 */
void net_wifi_apply_station(void)
{
  if (!wifi_started) return;
  if (wifi_creds_dirty) {
    wifi_creds_dirty = false;
    wifi_host_dirty = false; /* Join DHCP carries hostname */
    wifi_rejoin_pending = true;
  } else if (wifi_host_dirty) {
    wifi_host_dirty = false;
    wifi_renew_pending = true;
  }
}

void net_wifi_set_hostname(const char *hostname)
{
  if (!hostname || !hostname[0]) return;
  if (strncmp(wifi_hostname, hostname, sizeof(wifi_hostname) - 1) != 0) {
    wifi_host_dirty = true;
  }
  strncpy(wifi_hostname, hostname, sizeof(wifi_hostname) - 1);
  wifi_hostname[sizeof(wifi_hostname) - 1] = '\0';
  if (netif_default) netif_set_hostname(netif_default, wifi_hostname);
}
