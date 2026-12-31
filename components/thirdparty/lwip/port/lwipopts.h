/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * lwIP configuration for the OS-Anything EL0 microkernel port.
 *
 * The microkernel userland apps are single-threaded, so lwIP runs in NO_SYS=1
 * raw-API mode: the app owns the main loop and calls tcpip_poll(), which
 * drains net.v1 frames into ethernet_input and calls sys_check_timeouts().
 * No netconn/socket layer or OS threads are required.
 */

#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS                          1
#define SYS_LIGHTWEIGHT_PROT            0

#define LWIP_IPV4                       1
#define LWIP_IPV6                       0
#define LWIP_ARP                        1
#define LWIP_ETHERNET                   1
#define LWIP_ICMP                       1
#define LWIP_RAW                        1
#define LWIP_UDP                        1
#define LWIP_TCP                        1
#define LWIP_DNS                        0
#define LWIP_DHCP                       1
#define LWIP_DHCP_DOES_ACD_CHECK        0
#define LWIP_ACD                        0
#define LWIP_AUTOIP                     0
#define LWIP_IGMP                       0
#define LWIP_SNMP                       0

#define LWIP_NETCONN                    0
#define LWIP_SOCKET                     0
#define LWIP_NETIF_API                  0
#define LWIP_COMPAT_SOCKETS             0
#define LWIP_POSIX_SOCKETS_IO_NAMES     0
#define LWIP_SOCKET_POLL                0
#define LWIP_SOCKET_SELECT              0
#define LWIP_NETIF_HOSTNAME             0
#if defined(__wasm32__)
/* The browser has no raw host NIC.  Enable lwIP's own loopback netif so
 * 127.0.0.1 packets are processed by the real in-process lwIP stack. */
#define LWIP_NETIF_LOOPBACK             1
#define LWIP_NETIF_LOOPBACK_MULTITHREADING 0
#else
#define LWIP_NETIF_LOOPBACK             0
#endif
#define LWIP_STATS                      0
#define LWIP_DEBUG                      0
#define LWIP_PROVIDE_ERRNO              1

#define MEM_ALIGNMENT                   8
#define MEM_SIZE                        (512 * 1024)
#define MEMP_NUM_PBUF                   64
#define MEMP_NUM_UDP_PCB                4
#define MEMP_NUM_TCP_PCB                64
#define MEMP_NUM_TCP_PCB_LISTEN         4
#define MEMP_NUM_TCP_SEG                256
#define MEMP_NUM_ARP_QUEUE              8
#define MEMP_NUM_REASSDATA              4
#define PBUF_POOL_SIZE                  128
#define IP_REASSEMBLY                   1
#define IP_FRAG                         1
#define MEMP_NUM_SYS_TIMEOUT            16

#define TCP_MSS                         1460
#define LWIP_WND_SCALE                  1
#define TCP_RCV_SCALE                   4
#define TCP_WND                         (16 * TCP_MSS)
#define TCP_SND_BUF                     (16 * TCP_MSS)
#define TCP_SND_QUEUELEN                128
#define TCP_LISTEN_BACKLOG              1
#define TCP_DEFAULT_LISTEN_BACKLOG      4
#define TCP_MSL                         10000

#define LWIP_CHKSUM_ALGORITHM           2

/* Allow an ICMP ping to 127.0.0.1 to leave the netif so a host-backed
 * net.v1 provider can forward it to the real host network stack. */
#define LWIP_HOOK_IP4_ROUTE(dest) \
    (ip4_addr_isloopback(dest) ? netif_default : 0)

#endif /* LWIPOPTS_H */