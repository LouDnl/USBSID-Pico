/*
 * lwipopts.h - USBSID-Pico Network SID Device (NSD) build
 *
 * Tuned for latency over throughput: the NSD write ring already absorbs
 * bursts (net_ring.c), lwIP moves small packets off the wire quickly.
 * Based on pico-examples/pico_w/wifi/lwipopts_examples_common.h.
 */

#ifndef _LWIPOPTS_H
#define _LWIPOPTS_H

/* Bare-metal, single-threaded: driven entirely by cyw43_arch_poll() from
 * core 0 (pico_cyw43_arch_lwip_poll), never from an IRQ or a second core. */
#define NO_SYS                      1
#define LWIP_SOCKET                 0
#define LWIP_NETCONN                0
#define MEM_LIBC_MALLOC             0
#define MEMP_MEM_MALLOC             0
#define MEM_ALIGNMENT               4

/* Pool sizes: generous enough for one NSD TCP session plus the UDP
 * discovery responder, not sized for throughput.
 * PBUF_POOL_SIZE: RP2350 32, backs the 16-segment TCP_WND.
 *                 RP2040 24, backs the 8-segment TCP_WND. */
#define MEM_SIZE                    16000
#if defined(PICO_RP2350)
#define PBUF_POOL_SIZE              32
#else
#define PBUF_POOL_SIZE              24
#endif
#define MEMP_NUM_PBUF               24
#define MEMP_NUM_TCP_SEG            32
#define MEMP_NUM_ARP_QUEUE          10
#define MEMP_NUM_TCP_PCB            4
#define MEMP_NUM_TCP_PCB_LISTEN     2
#define MEMP_NUM_UDP_PCB            2
#define MEMP_NUM_SYS_TIMEOUT        8

#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    0
#define LWIP_NETIF_TX_SINGLE_PBUF   1

#define LWIP_TCP                    1
#define TCP_MSS                     1460
/* Receive window.
 * RP2350: 16 segments keep a heavy write stream flowing at WiFi RTT spikes
 *         and give a lost segment enough followers for fast retransmit.
 * RP2040: 8 segments, sized for its smaller RAM. */
#if defined(PICO_RP2350)
#define TCP_WND                     (16 * TCP_MSS)
#else
#define TCP_WND                     (8 * TCP_MSS)
#endif
#define TCP_SND_BUF                 (8 * TCP_MSS)
#define TCP_SND_QUEUELEN            ((4 * TCP_SND_BUF) / TCP_MSS)
#define LWIP_TCP_KEEPALIVE          1

#define LWIP_UDP                    1

#define LWIP_DHCP                   1
#define DHCP_DOES_ARP_CHECK         0
#define LWIP_DHCP_DOES_ACD_CHECK    0
#define LWIP_DNS                    0

#define LWIP_NETIF_HOSTNAME         1
#define LWIP_NETIF_STATUS_CALLBACK  1
#define LWIP_NETIF_LINK_CALLBACK    1

/* pico_rand is already linked (CMakeLists.txt TARGET_LL) - use it instead
 * of stdlib rand(), keeping this header free of its own <stdlib.h>. */
#include "pico/rand.h"
#define LWIP_RAND() ((u32_t)get_rand_32())

#ifndef NDEBUG
#define LWIP_DEBUG                  1
#define LWIP_STATS                  0
#define UDP_DEBUG                   LWIP_DBG_ON
#define TCP_DEBUG                   LWIP_DBG_OFF
#define DHCP_DEBUG                  LWIP_DBG_OFF
#define NETIF_DEBUG                 LWIP_DBG_ON
#define IP_DEBUG                    LWIP_DBG_OFF
#define ETHARP_DEBUG                LWIP_DBG_ON
#endif

/* lwIP counters for the NSD stats line (net_wifi.c), same rule as
 * NSD_DEBUG_STATS in nsd.h: on with USBSID_DEBUG unless
 * -DNSD_DEBUG_STATS=0. Every TU sees the same result, lwip_stats
 * layout stays consistent. Counters only, no display code. */
#if (defined(NSD_DEBUG_STATS) && NSD_DEBUG_STATS) || (!defined(NSD_DEBUG_STATS) && defined(USBSID_DEBUG))
#undef  LWIP_STATS
#define LWIP_STATS                  1
#define LWIP_STATS_DISPLAY          0
#define LINK_STATS                  1
#define IP_STATS                    1
#define TCP_STATS                   1
#define MEMP_STATS                  1
#define ETHARP_STATS                0
#define IPFRAG_STATS                0
#define ICMP_STATS                  0
#define IGMP_STATS                  0
#define UDP_STATS                   0
#define MEM_STATS                   0
#define SYS_STATS                   0
#define MIB2_STATS                  0
#endif

#if defined(USE_USB_NET)
/* USB CDC-NCM build: driven by net_usb_task() from core 0 after tud_task()
 * instead of cyw43_arch_poll(). One spare UDP pcb beside the DHCP client
 * or DHCP server and the discovery responder, for the client to server
 * switch. */
#undef  MEMP_NUM_UDP_PCB
#define MEMP_NUM_UDP_PCB            3
#endif

#endif /* _LWIPOPTS_H */
