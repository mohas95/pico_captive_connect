#ifndef _LWIPOPTS_H
#define _LWIPOPTS_H

// ---------------------------------------------------------------------------
// Default lwIP configuration shipped with pico_captive_connect.
//
// This file is only put on the include path when the CMake option
// PICO_CAPTIVE_CONNECT_DEFAULT_LWIPOPTS is ON (the default). If your project
// has its own lwipopts.h, turn that option OFF and make sure your file
// contains at least the settings marked "REQUIRED" below.
//
// The library is built for pico_cyw43_arch_lwip_threadsafe_background.
// ---------------------------------------------------------------------------

#ifndef NO_SYS
#define NO_SYS                      1      // REQUIRED (raw API, no RTOS)
#endif
#ifndef LWIP_SOCKET
#define LWIP_SOCKET                 0
#endif
#if PICO_CYW43_ARCH_POLL
#define MEM_LIBC_MALLOC             1
#else
// MEM_LIBC_MALLOC is incompatible with non-polling versions
#define MEM_LIBC_MALLOC             0
#endif
#define MEM_ALIGNMENT               4
#define MEM_SIZE                    (24 * 1024)
#define MEMP_NUM_TCP_SEG            (TCP_SND_QUEUELEN + 8)
#define MEMP_NUM_ARP_QUEUE          10
// TCP connections: MQTT (1) + web portal (up to 4) + spare for TIME_WAIT
#define MEMP_NUM_TCP_PCB            10
#define MEMP_NUM_TCP_PCB_LISTEN     4
#define MEMP_NUM_UDP_PCB            6
// REQUIRED: +1 for the MQTT cyclic timer, plus headroom
#define MEMP_NUM_SYS_TIMEOUT        (LWIP_NUM_SYS_TIMEOUT_INTERNAL + 4)
#define PBUF_POOL_SIZE              32
#define LWIP_ARP                    1
#define LWIP_ETHERNET               1
#define LWIP_ICMP                   1
#define LWIP_RAW                    1
#define TCP_MSS                     1460
#define TCP_WND                     (8 * TCP_MSS)
#define TCP_SND_BUF                 (6 * TCP_MSS)
#define TCP_SND_QUEUELEN            ((4 * (TCP_SND_BUF) + (TCP_MSS - 1)) / (TCP_MSS))
#define TCP_QUEUE_OOSEQ             0

#define LWIP_NETIF_STATUS_CALLBACK  1
#define LWIP_NETIF_LINK_CALLBACK    1
#define LWIP_NETIF_HOSTNAME         1      // REQUIRED (device hostname in DHCP)
#define LWIP_NETCONN                0
#define MEM_STATS                   0
#define SYS_STATS                   0
#define MEMP_STATS                  0
#define LINK_STATS                  0
#define LWIP_CHKSUM_ALGORITHM       3
#define LWIP_DHCP                   1      // REQUIRED
#define LWIP_IPV4                   1      // REQUIRED
#define LWIP_TCP                    1      // REQUIRED
#define LWIP_UDP                    1      // REQUIRED
#define LWIP_DNS                    1      // REQUIRED (MQTT broker hostnames)
#define LWIP_TCP_KEEPALIVE          1
#define LWIP_NETIF_TX_SINGLE_PBUF   1
#define DHCP_DOES_ARP_CHECK         0
#define LWIP_DHCP_DOES_ACD_CHECK    0

#define TCP_KEEPIDLE_DEFAULT        60000  // 60 s
#define TCP_KEEPINTVL_DEFAULT       10000  // 10 s
#define TCP_KEEPCNT_DEFAULT         3

// ---------------------------------------------------------------------------
// MQTT (lwIP defaults are very small; 256 bytes of output buffer meant that
// any topic + payload larger than ~250 bytes could never be published)
// ---------------------------------------------------------------------------
#define MQTT_OUTPUT_RINGBUF_SIZE    1024   // max size of one outgoing message incl. topic
#define MQTT_VAR_HEADER_BUFFER_LEN  256    // incoming topic + first payload chunk
#define MQTT_REQ_MAX_IN_FLIGHT      8
#define MQTT_CONNECT_TIMOUT         20     // seconds (lwIP spelling)

// ---------------------------------------------------------------------------
// Debug output. Everything stays OFF: lwIP debug messages are printed from
// the Wi-Fi background interrupt, and printing from there is slow enough to
// cause dropped packets and timeouts. Turn individual ones on only while
// debugging a specific problem.
// ---------------------------------------------------------------------------
#ifndef NDEBUG
#define LWIP_DEBUG                  1
#define LWIP_STATS                  1
#define LWIP_STATS_DISPLAY          1
#endif

#define ETHARP_DEBUG                LWIP_DBG_OFF
#define NETIF_DEBUG                 LWIP_DBG_OFF
#define PBUF_DEBUG                  LWIP_DBG_OFF
#define API_LIB_DEBUG               LWIP_DBG_OFF
#define API_MSG_DEBUG               LWIP_DBG_OFF
#define SOCKETS_DEBUG               LWIP_DBG_OFF
#define ICMP_DEBUG                  LWIP_DBG_OFF
#define INET_DEBUG                  LWIP_DBG_OFF
#define IP_DEBUG                    LWIP_DBG_OFF
#define IP_REASS_DEBUG              LWIP_DBG_OFF
#define RAW_DEBUG                   LWIP_DBG_OFF
#define MEM_DEBUG                   LWIP_DBG_OFF
#define MEMP_DEBUG                  LWIP_DBG_OFF
#define SYS_DEBUG                   LWIP_DBG_OFF
#define TCP_DEBUG                   LWIP_DBG_OFF
#define TCP_INPUT_DEBUG             LWIP_DBG_OFF
#define TCP_OUTPUT_DEBUG            LWIP_DBG_OFF
#define TCP_RTO_DEBUG               LWIP_DBG_OFF
#define TCP_CWND_DEBUG              LWIP_DBG_OFF
#define TCP_WND_DEBUG               LWIP_DBG_OFF
#define TCP_FR_DEBUG                LWIP_DBG_OFF
#define TCP_QLEN_DEBUG              LWIP_DBG_OFF
#define TCP_RST_DEBUG               LWIP_DBG_OFF
#define UDP_DEBUG                   LWIP_DBG_OFF
#define TCPIP_DEBUG                 LWIP_DBG_OFF
#define PPP_DEBUG                   LWIP_DBG_OFF
#define SLIP_DEBUG                  LWIP_DBG_OFF
#define DHCP_DEBUG                  LWIP_DBG_OFF
#define MQTT_DEBUG                  LWIP_DBG_OFF

#endif /* _LWIPOPTS_H */
