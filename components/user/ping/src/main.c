/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Minimal ICMP echo command built on the shared lwIP NO_SYS port.  It brings
 * up the net.v1 interface, waits for DHCP, then uses lwIP's raw ICMP API to
 * send Echo Requests and measure replies.
 */

#include "libuser.h"
#include "lwip_port.h"
#include "lwip/pbuf.h"
#include "lwip/raw.h"
#include "lwip/def.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip_addr.h"
#include "lwip/prot/icmp.h"
#include "lwip/prot/ip.h"
#include "lwip/prot/ip4.h"

#define PING_ID 0xAFAFU
#define PING_DATA_LEN 32U
#define PING_DEFAULT_COUNT 4U
#define PING_MAX_COUNT 32U
#define PING_TIMEOUT_MS 2000U
#define PING_INTERVAL_MS 200U
#define PING_DHCP_TIMEOUT_MS 15000U

typedef struct {
    struct raw_pcb *pcb;
    ip4_addr_t target;
    ip4_addr_t from;
    u16_t seq;
    unsigned int ttl;
    unsigned int bytes;
    int replied;
} ping_state_t;

static ping_state_t g_ping;

static unsigned int parse_u32(const char *s, unsigned int fallback) {
    if (!s || !s[0]) {
        return fallback;
    }
    unsigned long v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10UL + (unsigned long)(*s - '0');
        if (v > 100000UL) {
            break;
        }
        s++;
    }
    if (*s != 0 || v == 0) {
        return fallback;
    }
    return (unsigned int)v;
}

static int parse_args(int argc, char **argv, ip4_addr_t *target,
                      unsigned int *count) {
    const char *host = 0;
    unsigned int c = PING_DEFAULT_COUNT;
    for (int i = 1; i < argc; i++) {
        if (oa_str_eq(argv[i], "-c") && i + 1 < argc) {
            c = parse_u32(argv[++i], 0);
            if (c == 0) {
                return -22;
            }
            if (c > PING_MAX_COUNT) {
                c = PING_MAX_COUNT;
            }
        } else if (oa_str_eq(argv[i], "-h") || oa_str_eq(argv[i], "--help")) {
            return 1;
        } else if (argv[i][0] == '-') {
            return -22;
        } else if (host) {
            return -22;
        } else {
            host = argv[i];
        }
    }
    if (!host || !ip4addr_aton(host, target)) {
        return -22;
    }
    *count = c;
    return 0;
}

static void ping_usage(void) {
    oa_puts("usage: ping [-c count] <ipv4>\n");
}

static void ping_prepare_echo(struct icmp_echo_hdr *iecho, u16_t len,
                              u16_t seq) {
    unsigned int data_len = len > sizeof(*iecho)
                                ? (unsigned int)(len - sizeof(*iecho))
                                : 0;
    ICMPH_TYPE_SET(iecho, ICMP_ECHO);
    ICMPH_CODE_SET(iecho, 0);
    iecho->chksum = 0;
    iecho->id = PING_ID;
    iecho->seqno = lwip_htons(seq);
    unsigned char *data = (unsigned char *)(iecho + 1);
    for (unsigned int i = 0; i < data_len; i++) {
        data[i] = (unsigned char)i;
    }
    iecho->chksum = inet_chksum(iecho, len);
}

static u8_t ping_recv_cb(void *arg, struct raw_pcb *pcb, struct pbuf *p,
                         const ip_addr_t *addr) {
    (void)arg;
    (void)pcb;
    if (!p || !addr) {
        return 0;
    }
    if (p->tot_len < IP_HLEN + sizeof(struct icmp_echo_hdr)) {
        return 0;
    }
    unsigned char ipbuf[IP_HLEN];
    if (pbuf_copy_partial(p, ipbuf, IP_HLEN, 0) != IP_HLEN) {
        return 0;
    }
    unsigned int ihl = (unsigned int)(ipbuf[0] & 0x0fU) * 4U;
    if (ihl < IP_HLEN ||
        p->tot_len < ihl + sizeof(struct icmp_echo_hdr)) {
        return 0;
    }
    struct icmp_echo_hdr echo;
    if (pbuf_copy_partial(p, &echo, sizeof(echo), (u16_t)ihl) !=
        sizeof(echo)) {
        return 0;
    }
    if (echo.type != ICMP_ER || echo.id != PING_ID ||
        echo.seqno != lwip_htons(g_ping.seq)) {
        return 0;
    }
    g_ping.replied = 1;
    g_ping.ttl = (unsigned int)ipbuf[8];
    g_ping.bytes = (unsigned int)(p->tot_len - ihl);
    g_ping.from = *ip_2_ip4(addr);
    pbuf_free(p);
    return 1;
}

static int ping_send_echo(struct raw_pcb *pcb, const ip4_addr_t *target,
                          u16_t seq) {
    u16_t len = (u16_t)(sizeof(struct icmp_echo_hdr) + PING_DATA_LEN);
    struct pbuf *p = pbuf_alloc(PBUF_IP, len, PBUF_RAM);
    if (!p) {
        return -12;
    }
    if (p->len != p->tot_len || p->next != 0) {
        pbuf_free(p);
        return -5;
    }
    struct icmp_echo_hdr *iecho = (struct icmp_echo_hdr *)p->payload;
    ping_prepare_echo(iecho, len, seq);
    ip_addr_t dst;
    ip_addr_copy_from_ip4(dst, *target);
    err_t err = raw_sendto(pcb, p, &dst);
    pbuf_free(p);
    return err == ERR_OK ? 0 : -5;
}

static int ping_wait_network(void) {
    if (tcpip_init("net0") != 0) {
        oa_puts("[ping] net init failed\n");
        return -1;
    }
    unsigned int start = tcpip_now_ms();
    for (;;) {
        tcpip_poll();
        if (tcpip_link_up() && tcpip_have_ip()) {
            char ip[16];
            tcpip_ip_string(ip, sizeof(ip));
            oa_puts("[ping] local ");
            oa_puts(ip);
            oa_puts("\n");
            return 0;
        }
        unsigned int now = tcpip_now_ms();
        if (now - start >= PING_DHCP_TIMEOUT_MS) {
            oa_puts("[ping] network timeout (link=");
            oa_puts(tcpip_link_up() ? "up" : "down");
            oa_puts(" ip=none)\n");
            return -1;
        }
        oa_sleep_ms(10);
    }
}

int main(int argc, char **argv) {
    ip4_addr_t target;
    unsigned int count = PING_DEFAULT_COUNT;
    int prc = parse_args(argc, argv, &target, &count);
    if (prc == 1) {
        ping_usage();
        return 0;
    }
    if (prc != 0) {
        ping_usage();
        return 2;
    }
    if (ping_wait_network() != 0) {
        return 1;
    }

    struct raw_pcb *pcb = raw_new(IP_PROTO_ICMP);
    if (!pcb) {
        oa_puts("[ping] raw ICMP alloc failed\n");
        return 1;
    }
    raw_recv(pcb, ping_recv_cb, 0);
    raw_bind(pcb, IP_ADDR_ANY);

    char target_text[16];
    ip4addr_ntoa_r(&target, target_text, (int)sizeof(target_text));
    char line[128];
    oa_snprintf(line, sizeof(line),
                "[ping] PING %s (%s) 32 data bytes\n",
                target_text, target_text);
    oa_puts(line);

    g_ping.pcb = pcb;
    g_ping.target = target;
    unsigned int sent = 0;
    unsigned int received = 0;
    for (unsigned int i = 1; i <= count; i++) {
        g_ping.seq = (u16_t)i;
        g_ping.replied = 0;
        g_ping.ttl = 0;
        g_ping.bytes = 0;
        unsigned int start = tcpip_now_ms();
        int rc = ping_send_echo(pcb, &target, (u16_t)i);
        sent++;
        if (rc != 0) {
            oa_puts("[ping] send failed\n");
        } else {
            for (;;) {
                tcpip_poll();
                if (g_ping.replied) {
                    break;
                }
                unsigned int now = tcpip_now_ms();
                if (now - start >= PING_TIMEOUT_MS) {
                    break;
                }
                oa_sleep_ms(10);
            }
        }
        unsigned int elapsed = tcpip_now_ms() - start;
        if (g_ping.replied) {
            char from_text[16];
            ip4addr_ntoa_r(&g_ping.from, from_text, (int)sizeof(from_text));
            oa_snprintf(line, sizeof(line),
                        "[ping] %u bytes from %s: icmp_seq=%u ttl=%u time=%u ms\n",
                        g_ping.bytes, from_text, i, g_ping.ttl, elapsed);
            oa_puts(line);
            received++;
        } else {
            oa_snprintf(line, sizeof(line),
                        "[ping] request timeout icmp_seq=%u\n", i);
            oa_puts(line);
        }
        if (i < count) {
            oa_sleep_ms(PING_INTERVAL_MS);
        }
    }
    unsigned int loss = sent ? ((sent - received) * 100U) / sent : 100U;
    oa_snprintf(line, sizeof(line),
                "[ping] %u packets transmitted, %u received, %u%% packet loss\n",
                sent, received, loss);
    oa_puts(line);
    oa_puts("[ping] done\n");
    raw_remove(pcb);
    return received > 0 ? 0 : 1;
}
