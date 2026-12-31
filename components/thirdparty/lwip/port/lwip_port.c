/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * lwIP NO_SYS=1 port for OS-Anything (libuser-backed, backend agnostic).
 *
 * The netif is backed by net.v1 (raw Ethernet frames through system/net IPC),
 * which keeps the lwIP core free of OS-specific syscalls.  Single-threaded
 * callers drive RX/TX and timers from their main loop with tcpip_poll().
 */

#include "lwip_port.h"

#include "lwip/opt.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/ip4_addr.h"
#include "lwip/pbuf.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

#include "libuser.h"
#include "net.h"
#include <string.h>

#define ETH_FRAME_MAX 1600
#define ETH_RX_BURST 8
#define LINK_POLL_MS 500

static struct netif g_netif;
static int g_dev = -1;
static int g_ready;
static unsigned int g_now_ms;
static unsigned int g_link_poll_ms;
static int g_link_up;
static unsigned int g_rand = 0x12345678U;
static unsigned char g_mac[6];
static unsigned char g_rx_frame[ETH_FRAME_MAX];
static unsigned char g_tx_frame[ETH_FRAME_MAX];

static void port_update_now(void) {
    long ms = oa_clock_ms();
    if (ms >= 0) {
        g_now_ms = (unsigned int)ms;
    }
}

u32_t sys_now(void) {
    return g_now_ms;
}

void sys_init(void) {
}

unsigned int tcpip_now_ms(void) {
    port_update_now();
    return g_now_ms;
}

unsigned int tcpip_rand(void) {
    g_rand = g_rand * 1103515245U + 12345U + g_now_ms;
    return g_rand;
}

static err_t low_level_output(struct netif *netif, struct pbuf *p) {
    (void)netif;
    if (!p || p->tot_len == 0 || p->tot_len > ETH_FRAME_MAX || g_dev < 0) {
        return ERR_BUF;
    }
    u16_t n = pbuf_copy_partial(p, g_tx_frame, p->tot_len, 0);
    if (n != p->tot_len) {
        return ERR_BUF;
    }
    int written = net_write(g_dev, g_tx_frame, (unsigned int)n);
    if (written <= 0) {
        return ERR_IF;
    }
    return ERR_OK;
}

static err_t ethernetif_init(struct netif *netif) {
    if (!netif) {
        return ERR_ARG;
    }
    netif->name[0] = 'e';
    netif->name[1] = 't';
    netif->hwaddr_len = ETH_HWADDR_LEN;
    for (int i = 0; i < ETH_HWADDR_LEN; i++) {
        netif->hwaddr[i] = g_mac[i];
    }
    netif->mtu = 1500;
    netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP |
                   NETIF_FLAG_ETHERNET;
    netif->output = etharp_output;
    netif->linkoutput = low_level_output;
    return ERR_OK;
}

static void port_refresh_mac(void) {
    if (g_dev < 0) {
        return;
    }
    unsigned char mac[6];
    if (net_mac(g_dev, mac) != 0) {
        return;
    }
    int nonzero = 0;
    for (int i = 0; i < 6; i++) {
        if (mac[i]) {
            nonzero = 1;
        }
    }
    if (!nonzero || memcmp(mac, g_mac, 6) == 0) {
        return;
    }
    for (int i = 0; i < 6; i++) {
        g_mac[i] = mac[i];
        g_netif.hwaddr[i] = mac[i];
    }
}

static void port_poll_link(void) {
    if (g_dev < 0) {
        return;
    }
    if (g_link_poll_ms != 0 && (g_now_ms - g_link_poll_ms) < LINK_POLL_MS) {
        return;
    }
    g_link_poll_ms = g_now_ms;
    port_refresh_mac();
    unsigned int speed = 0;
    unsigned int duplex = 0;
    int link = net_link(g_dev, &speed, &duplex);
    if (link > 0 && !g_link_up) {
        g_link_up = 1;
        netif_set_link_up(&g_netif);
    } else if (link <= 0 && g_link_up) {
        g_link_up = 0;
        netif_set_link_down(&g_netif);
    }
}

static void port_drain(void) {
    if (g_dev < 0) {
        return;
    }
    for (int i = 0; i < ETH_RX_BURST; i++) {
        int n = net_read(g_dev, g_rx_frame, sizeof(g_rx_frame));
        if (n <= 0) {
            break;
        }
        if (n < 14) {
            continue;
        }
        struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)n, PBUF_POOL);
        if (!p) {
            break;
        }
        if (pbuf_take(p, g_rx_frame, (u16_t)n) != ERR_OK) {
            pbuf_free(p);
            break;
        }
        if (g_netif.input(p, &g_netif) != ERR_OK) {
            pbuf_free(p);
        }
    }
}

int tcpip_init(const char *net_name) {
    if (g_ready) {
        return 0;
    }
    port_update_now();
#if defined(__wasm32__)
    (void)net_name;
    lwip_init();
    g_dev = -1;
    g_link_up = 1;
    g_ready = 1;
    return 0;
#endif
    g_dev = net_open(net_name && net_name[0] ? net_name : 0);
    if (g_dev < 0) {
        return g_dev;
    }
    if (net_mac(g_dev, g_mac) != 0) {
        net_close(g_dev);
        g_dev = -1;
        return -1;
    }
    lwip_init();
    ip4_addr_t ip;
    ip4_addr_t mask;
    ip4_addr_t gw;
    IP4_ADDR(&ip, 0, 0, 0, 0);
    IP4_ADDR(&mask, 0, 0, 0, 0);
    IP4_ADDR(&gw, 0, 0, 0, 0);
    if (!netif_add(&g_netif, &ip, &mask, &gw, 0, ethernetif_init,
                   ethernet_input)) {
        net_close(g_dev);
        g_dev = -1;
        return -1;
    }
    netif_set_default(&g_netif);
    netif_set_up(&g_netif);
    if (dhcp_start(&g_netif) != ERR_OK) {
        net_close(g_dev);
        g_dev = -1;
        return -1;
    }
    g_link_poll_ms = 0;
    g_link_up = 0;
    port_poll_link();
    g_ready = 1;
    return 0;
}

int tcpip_poll(void) {
    if (!g_ready) {
        return -1;
    }
    port_update_now();
#if defined(__wasm32__) && LWIP_NETIF_LOOPBACK
    netif_poll_all();
#else
    port_poll_link();
    port_drain();
#endif
    sys_check_timeouts();
    return 0;
}

int tcpip_have_ip(void) {
#if defined(__wasm32__)
    return g_ready ? 1 : 0;
#else
    return g_ready && dhcp_supplied_address(&g_netif) ? 1 : 0;
#endif
}

unsigned int tcpip_local_ipv4(void) {
    if (!g_ready) {
        return 0;
    }
#if defined(__wasm32__)
    return 0x0100007FUL; /* 127.0.0.1 in network byte order */
#else
    return ip4_addr_get_u32(netif_ip4_addr(&g_netif));
#endif
}

int tcpip_link_up(void) {
    return g_ready && g_link_up ? 1 : 0;
}

void tcpip_ip_string(char *out, unsigned int len) {
    if (!out || len == 0) {
        return;
    }
    if (!g_ready || len < 8) {
        if (len > 0) {
            out[0] = 0;
        }
        return;
    }
#if defined(__wasm32__)
    const char *loopback = "127.0.0.1";
    unsigned int i = 0;
    while (loopback[i] && i + 1 < len) {
        out[i] = loopback[i];
        i++;
    }
    out[i] = 0;
#else
    (void)ip4addr_ntoa_r(netif_ip4_addr(&g_netif), out, (int)len);
#endif
}

int tcpip_net_stats(unsigned int *stats, unsigned int count) {
    if (g_dev < 0) {
        return -1;
    }
    if (!stats || count == 0) {
        return -22;
    }
    return net_stats(g_dev, stats, count);
}