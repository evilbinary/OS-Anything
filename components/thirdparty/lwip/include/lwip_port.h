/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * lwIP port lifecycle API for OS-Anything user apps through libuser.
 *
 * The lwIP raw API (lwip/tcp.h, lwip/pbuf.h, ...) is available directly to
 * consumers; this module owns the net.v1-backed netif, periodic polling and
 * lwIP's time base (sys_now()).
 */

#ifndef OA_LWIP_PORT_H
#define OA_LWIP_PORT_H

#define LWIP_PORT_IP_A 192U
#define LWIP_PORT_IP_B 168U
#define LWIP_PORT_IP_C 1U
#define LWIP_PORT_IP_D 250U
#define LWIP_PORT_GW_D 1U

int tcpip_init(const char *net_name);
int tcpip_poll(void);
unsigned int tcpip_now_ms(void);
unsigned int tcpip_rand(void);
int tcpip_have_ip(void);
unsigned int tcpip_local_ipv4(void);
int tcpip_link_up(void);
void tcpip_ip_string(char *out, unsigned int len);
int tcpip_net_stats(unsigned int *stats, unsigned int count);

#endif /* OA_LWIP_PORT_H */