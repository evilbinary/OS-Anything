/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Host-simulated Ethernet device backed by the real host network stack.
 *
 * net.v1 carries raw Ethernet frames from lwIP.  This driver adapts them to
 * the host OS instead of faking protocol replies:
 *   - DHCP hands lwIP the host's real interface address/mask/gateway/DNS
 *   - ARP requests are resolved through the host ARP/neighbor table
 *   - ICMP echo requests are forwarded to the real host ICMP stack
 *     (IcmpSendEcho on Windows; ICMP sockets on POSIX), and the real reply
 *     is converted back into an Ethernet/IPv4/ICMP frame for lwIP.
 */

#include "net.h"

#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#if defined(__linux__)
#include <net/if_arp.h>
#endif
#endif

#define NET_SIM_HANDLES 4
#define NET_SIM_RXQ 16
#define NET_SIM_FRAME_MAX OA_NET_FRAME_MAX
#define NET_SIM_ARP_CACHE 16

#define ETH_HLEN 14
#define ETH_TYPE_IPV4 0x0800
#define ETH_TYPE_ARP 0x0806

#define IP_PROTO_ICMP 1
#define IP_PROTO_UDP 17

typedef struct {
    unsigned char ip[4];
    unsigned char mask[4];
    unsigned char gw[4];
    unsigned char dns[4];
    unsigned char mac[6];
    int valid;
} host_net_cfg_t;

typedef struct {
    unsigned char ip[4];
    unsigned char mac[6];
    int valid;
} host_arp_entry_t;

static host_net_cfg_t g_host;
static host_arp_entry_t g_arp_cache[NET_SIM_ARP_CACHE];

static int g_used[NET_SIM_HANDLES];
static int g_open_count;
static unsigned char g_rx[NET_SIM_RXQ][NET_SIM_FRAME_MAX];
static unsigned int g_rx_len[NET_SIM_RXQ];
static int g_rx_head;
static int g_rx_tail;
static int g_rx_count;
static unsigned int g_tx_frames;
static unsigned int g_rx_frames;
static unsigned short g_ip_id = 1;
static int g_host_ready;

#ifdef _WIN32
static HANDLE g_icmp_handle;
static int g_wsa_ready;
#endif

static unsigned short rd16(const unsigned char *p) {
    return (unsigned short)(((unsigned short)p[0] << 8) | p[1]);
}

static unsigned int rd32(const unsigned char *p) {
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static void wr16(unsigned char *p, unsigned short v) {
    p[0] = (unsigned char)(v >> 8);
    p[1] = (unsigned char)v;
}

static void wr32(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v >> 24);
    p[1] = (unsigned char)(v >> 16);
    p[2] = (unsigned char)(v >> 8);
    p[3] = (unsigned char)v;
}

static int ip_nonzero(const unsigned char ip[4]) {
    return ip[0] || ip[1] || ip[2] || ip[3];
}

static int ip_is_loopback(const unsigned char ip[4]) {
    return ip[0] == 127;
}

static int ip_is_linklocal(const unsigned char ip[4]) {
    return ip[0] == 169 && ip[1] == 254;
}

static unsigned short csum16(const unsigned char *p, unsigned int len) {
    unsigned int sum = 0;
    while (len > 1) {
        sum += ((unsigned int)p[0] << 8) | p[1];
        p += 2;
        len -= 2;
    }
    if (len) {
        sum += (unsigned int)p[0] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xffffU) + (sum >> 16);
    }
    return (unsigned short)(~sum & 0xffffU);
}

static int queue_frame(const unsigned char *frame, unsigned int len) {
    if (!frame || len < ETH_HLEN || len > NET_SIM_FRAME_MAX) {
        return -22;
    }
    if (g_rx_count >= NET_SIM_RXQ) {
        return -105;
    }
    memcpy(g_rx[g_rx_head], frame, len);
    g_rx_len[g_rx_head] = len;
    g_rx_head = (g_rx_head + 1) % NET_SIM_RXQ;
    g_rx_count++;
    g_rx_frames++;
    return (int)len;
}

/* ------------------------------------------------------------------ */
/* Host network discovery                                             */
/* ------------------------------------------------------------------ */

static void mask_from_prefix(unsigned int prefix, unsigned char out[4]) {
    unsigned int mask = 0;
    if (prefix >= 32) {
        mask = 0xffffffffU;
    } else if (prefix > 0) {
        mask = 0xffffffffU << (32 - prefix);
    }
    out[0] = (unsigned char)(mask >> 24);
    out[1] = (unsigned char)(mask >> 16);
    out[2] = (unsigned char)(mask >> 8);
    out[3] = (unsigned char)mask;
}

static void set_fallback_host_net(void) {
    static const unsigned char ip[4] = {10, 0, 2, 15};
    static const unsigned char mask[4] = {255, 255, 255, 0};
    static const unsigned char gw[4] = {10, 0, 2, 2};
    static const unsigned char mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    memcpy(g_host.ip, ip, 4);
    memcpy(g_host.mask, mask, 4);
    memcpy(g_host.gw, gw, 4);
    memcpy(g_host.dns, gw, 4);
    memcpy(g_host.mac, mac, 6);
    g_host.valid = 1;
}

#ifdef _WIN32
static int query_host_net_windows(void) {
    ULONG size = 16 * 1024;
    PIP_ADAPTER_ADDRESSES addrs = NULL;
    ULONG rc = ERROR_BUFFER_OVERFLOW;
    for (int tries = 0; tries < 3; tries++) {
        addrs = (PIP_ADAPTER_ADDRESSES)malloc(size);
        if (!addrs) {
            return 0;
        }
        rc = GetAdaptersAddresses(
            AF_INET,
            GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                GAA_FLAG_INCLUDE_GATEWAYS,
            NULL, addrs, &size);
        if (rc != ERROR_BUFFER_OVERFLOW) {
            break;
        }
        free(addrs);
        addrs = NULL;
    }
    if (rc != NO_ERROR || !addrs) {
        free(addrs);
        return 0;
    }
    int found = 0;
    int found_gateway = 0;
    for (PIP_ADAPTER_ADDRESSES a = addrs; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp) {
            continue;
        }
        if (a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
            continue;
        }
        if (a->PhysicalAddressLength < 6 || !a->PhysicalAddress) {
            continue;
        }
        unsigned char ip[4] = {0, 0, 0, 0};
        unsigned char mask[4] = {255, 255, 255, 0};
        int have_ip = 0;
        for (PIP_ADAPTER_UNICAST_ADDRESS u = a->FirstUnicastAddress;
             u; u = u->Next) {
            if (!u->Address.lpSockaddr ||
                u->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            const struct sockaddr_in *sin =
                (const struct sockaddr_in *)u->Address.lpSockaddr;
            memcpy(ip, &sin->sin_addr, 4);
            if (!ip_nonzero(ip) || ip_is_loopback(ip) ||
                ip_is_linklocal(ip)) {
                continue;
            }
            mask_from_prefix(u->OnLinkPrefixLength, mask);
            have_ip = 1;
            break;
        }
        if (!have_ip) {
            continue;
        }
        unsigned char gw[4] = {0, 0, 0, 0};
        for (PIP_ADAPTER_GATEWAY_ADDRESS g = a->FirstGatewayAddress;
             g; g = g->Next) {
            if (!g->Address.lpSockaddr ||
                g->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            const struct sockaddr_in *sin =
                (const struct sockaddr_in *)g->Address.lpSockaddr;
            memcpy(gw, &sin->sin_addr, 4);
            if (ip_nonzero(gw)) {
                break;
            }
        }
        unsigned char dns[4] = {0, 0, 0, 0};
        for (PIP_ADAPTER_DNS_SERVER_ADDRESS d = a->FirstDnsServerAddress;
             d; d = d->Next) {
            if (!d->Address.lpSockaddr ||
                d->Address.lpSockaddr->sa_family != AF_INET) {
                continue;
            }
            const struct sockaddr_in *sin =
                (const struct sockaddr_in *)d->Address.lpSockaddr;
            memcpy(dns, &sin->sin_addr, 4);
            if (ip_nonzero(dns)) {
                break;
            }
        }
        int has_gw = ip_nonzero(gw);
        if (!found || (has_gw && !found_gateway)) {
            memcpy(g_host.ip, ip, 4);
            memcpy(g_host.mask, mask, 4);
            memcpy(g_host.gw, gw, 4);
            memcpy(g_host.dns, dns, 4);
            memcpy(g_host.mac, a->PhysicalAddress, 6);
            g_host.valid = 1;
            found = 1;
            found_gateway = has_gw;
        }
        if (found_gateway) {
            break;
        }
    }
    free(addrs);
    return found;
}

static int host_arp_resolve(const unsigned char ip[4], unsigned char mac[6]) {
    IPAddr dst = 0;
    IPAddr src = 0;
    memcpy(&dst, ip, 4);
    memcpy(&src, g_host.ip, 4);
    ULONG out[2] = {0, 0};
    ULONG len = 6;
    DWORD rc = SendARP(dst, src, out, &len);
    if (rc != NO_ERROR || len < 6) {
        return 0;
    }
    memcpy(mac, out, 6);
    return 1;
}

static int host_icmp_echo(const unsigned char target[4],
                          const unsigned char *icmp_req,
                          unsigned int icmp_len, unsigned int *ttl,
                          unsigned int *rtt_ms) {
    if (!g_wsa_ready) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
            g_wsa_ready = 1;
        }
    }
    if (!g_icmp_handle) {
        g_icmp_handle = IcmpCreateFile();
        if (g_icmp_handle == INVALID_HANDLE_VALUE) {
            g_icmp_handle = NULL;
            return 0;
        }
    }
    IPAddr dst = 0;
    memcpy(&dst, target, 4);
    unsigned char data[512];
    unsigned int dlen = icmp_len > 8 ? icmp_len - 8 : 0;
    if (dlen > sizeof(data)) {
        dlen = sizeof(data);
    }
    if (dlen) {
        memcpy(data, icmp_req + 8, dlen);
    }
    unsigned char reply[sizeof(ICMP_ECHO_REPLY) + sizeof(data) + 64]
        __attribute__((aligned(8)));
    memset(reply, 0, sizeof(reply));
    DWORD count = IcmpSendEcho(g_icmp_handle, dst, data, (WORD)dlen, NULL,
                               reply, (DWORD)sizeof(reply), 1000);
    if (count == 0) {
        return 0;
    }
    const ICMP_ECHO_REPLY *er = (const ICMP_ECHO_REPLY *)(const void *)reply;
    if (er->Status != IP_SUCCESS) {
        return 0;
    }
    *ttl = er->Options.Ttl ? er->Options.Ttl : 128;
    *rtt_ms = er->RoundTripTime;
    return 1;
}
#else /* POSIX */
static int query_host_net_posix(void) {
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) != 0) {
        return 0;
    }
    int found = 0;
    for (struct ifaddrs *ifa = ifs; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if (!(ifa->ifa_flags & IFF_UP) ||
            (ifa->ifa_flags & IFF_LOOPBACK)) {
            continue;
        }
        const struct sockaddr_in *sin =
            (const struct sockaddr_in *)ifa->ifa_addr;
        const struct sockaddr_in *nmask =
            (const struct sockaddr_in *)ifa->ifa_netmask;
        unsigned char ip[4];
        memcpy(ip, &sin->sin_addr, 4);
        if (!ip_nonzero(ip) || ip_is_linklocal(ip)) {
            continue;
        }
        unsigned char mask[4] = {255, 255, 255, 0};
        if (nmask) {
            memcpy(mask, &nmask->sin_addr, 4);
        }
        unsigned char mac[6] = {0x02, 0, 0, 0, 0, 1};
        int fd = socket(AF_INET, SOCK_DGRAM, 0);
        if (fd >= 0) {
            struct ifreq ifr;
            memset(&ifr, 0, sizeof(ifr));
            strncpy(ifr.ifr_name, ifa->ifa_name, IFNAMSIZ - 1);
            if (ioctl(fd, SIOCGIFHWADDR, &ifr) == 0) {
                memcpy(mac, ifr.ifr_hwaddr.sa_data, 6);
            }
            close(fd);
        }
        memcpy(g_host.ip, ip, 4);
        memcpy(g_host.mask, mask, 4);
        memcpy(g_host.mac, mac, 6);
        g_host.valid = 1;
        found = 1;
        if (ifa->ifa_flags & IFF_RUNNING) {
            break;
        }
    }
    freeifaddrs(ifs);
    if (!found) {
        return 0;
    }
#if defined(__linux__)
    FILE *f = fopen("/proc/net/route", "r");
    if (f) {
        char line[256];
        if (fgets(line, sizeof(line), f)) {
            while (fgets(line, sizeof(line), f)) {
                char name[32];
                unsigned int dest = 0, gw = 0, flags = 0;
                if (sscanf(line, "%31s %x %x %x", name, &dest, &gw,
                           &flags) == 4 &&
                    dest == 0 && (flags & 1U)) {
                    g_host.gw[0] = (unsigned char)(gw & 0xff);
                    g_host.gw[1] = (unsigned char)((gw >> 8) & 0xff);
                    g_host.gw[2] = (unsigned char)((gw >> 16) & 0xff);
                    g_host.gw[3] = (unsigned char)((gw >> 24) & 0xff);
                    break;
                }
            }
        }
        fclose(f);
    }
#endif
    if (!ip_nonzero(g_host.gw)) {
        static const unsigned char fallback_gw[4] = {10, 0, 2, 2};
        memcpy(g_host.gw, fallback_gw, 4);
    }
    memcpy(g_host.dns, g_host.gw, 4);
    return 1;
}

static int host_arp_resolve(const unsigned char ip[4], unsigned char mac[6]) {
#if defined(__linux__) && defined(SIOCGARP)
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return 0;
    }
    struct arpreq req;
    memset(&req, 0, sizeof(req));
    struct sockaddr_in *sin = (struct sockaddr_in *)&req.arp_pa;
    sin->sin_family = AF_INET;
    memcpy(&sin->sin_addr, ip, 4);
    int ok = 0;
    if (ioctl(fd, SIOCGARP, &req) == 0 && (req.arp_flags & ATF_COM)) {
        memcpy(mac, req.arp_ha.sa_data, 6);
        ok = 1;
    }
    close(fd);
    if (ok) {
        return 1;
    }
#else
    (void)ip;
    (void)mac;
#endif
    return 0;
}

static long long mono_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static int host_icmp_exchange(int fd, int raw_socket,
                              const unsigned char target[4],
                              const unsigned char *icmp_req,
                              unsigned int icmp_len, unsigned int *ttl,
                              unsigned int *rtt_ms) {
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    memcpy(&dst.sin_addr, target, 4);
    unsigned char packet[1600];
    if (icmp_len > sizeof(packet)) {
        return 0;
    }
    memcpy(packet, icmp_req, icmp_len);
    packet[0] = 8;
    packet[1] = 0;
    wr16(packet + 2, 0);
    wr16(packet + 2, csum16(packet, icmp_len));
    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    long long start = mono_ms();
    if (sendto(fd, packet, icmp_len, 0, (struct sockaddr *)&dst,
               sizeof(dst)) != (ssize_t)icmp_len) {
        return 0;
    }
    unsigned char reply[1600];
    struct sockaddr_in from;
    socklen_t flen = sizeof(from);
    ssize_t n = recvfrom(fd, reply, sizeof(reply), 0,
                         (struct sockaddr *)&from, &flen);
    if (n < 8) {
        return 0;
    }
    const unsigned char *icmp = reply;
    unsigned int bytes = (unsigned int)n;
    unsigned int reply_ttl = 64;
    if ((reply[0] >> 4) == 4) {
        if (n < 28) {
            return 0;
        }
        unsigned int ihl = (unsigned int)(reply[0] & 0x0fU) * 4U;
        if (ihl < 20 || ihl + 8 > bytes) {
            return 0;
        }
        reply_ttl = reply[8];
        icmp = reply + ihl;
        bytes -= ihl;
    }
    (void)raw_socket;
    if (icmp[0] != 0 || bytes < 8) {
        return 0;
    }
    long long elapsed = mono_ms() - start;
    *ttl = reply_ttl ? reply_ttl : 64;
    *rtt_ms = elapsed > 0 ? (unsigned int)elapsed : 0;
    return 1;
}

static int host_icmp_echo(const unsigned char target[4],
                          const unsigned char *icmp_req,
                          unsigned int icmp_len, unsigned int *ttl,
                          unsigned int *rtt_ms) {
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
    int raw = 0;
    if (fd < 0) {
        fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
        raw = 1;
    }
    if (fd < 0) {
        return 0;
    }
    int ok = host_icmp_exchange(fd, raw, target, icmp_req, icmp_len,
                                ttl, rtt_ms);
    if (!ok && !raw) {
        close(fd);
        fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
        if (fd >= 0) {
            ok = host_icmp_exchange(fd, 1, target, icmp_req, icmp_len,
                                    ttl, rtt_ms);
        }
    }
    if (fd >= 0) {
        close(fd);
    }
    return ok;
}
#endif /* _WIN32 */

static void host_net_query(void) {
    if (g_host_ready) {
        return;
    }
    memset(&g_host, 0, sizeof(g_host));
    memset(g_arp_cache, 0, sizeof(g_arp_cache));
#ifdef _WIN32
    if (!query_host_net_windows())
#else
    if (!query_host_net_posix())
#endif
    {
        set_fallback_host_net();
    }
    if (!ip_nonzero(g_host.gw)) {
        static const unsigned char fallback_gw[4] = {10, 0, 2, 2};
        memcpy(g_host.gw, fallback_gw, 4);
    }
    if (!ip_nonzero(g_host.dns)) {
        memcpy(g_host.dns, g_host.gw, 4);
    }
    g_host_ready = 1;
}

/* ------------------------------------------------------------------ */
/* ARP cache / translation                                            */
/* ------------------------------------------------------------------ */

static int arp_cache_lookup(const unsigned char ip[4],
                            unsigned char mac[6]) {
    for (int i = 0; i < NET_SIM_ARP_CACHE; i++) {
        if (g_arp_cache[i].valid &&
            memcmp(g_arp_cache[i].ip, ip, 4) == 0) {
            memcpy(mac, g_arp_cache[i].mac, 6);
            return 1;
        }
    }
    return 0;
}

static int arp_mac_for(const unsigned char ip[4], unsigned char mac[6]) {
    if (arp_cache_lookup(ip, mac)) {
        return 1;
    }
    if (memcmp(ip, g_host.ip, 4) == 0) {
        memcpy(mac, g_host.mac, 6);
    } else if (!host_arp_resolve(ip, mac)) {
        if (!host_arp_resolve(g_host.gw, mac)) {
            static const unsigned char peer_mac[6] = {
                0x02, 0x00, 0x00, 0x00, 0x00, 0x02};
            memcpy(mac, peer_mac, 6);
        }
    }
    for (int i = 0; i < NET_SIM_ARP_CACHE; i++) {
        if (!g_arp_cache[i].valid) {
            memcpy(g_arp_cache[i].ip, ip, 4);
            memcpy(g_arp_cache[i].mac, mac, 6);
            g_arp_cache[i].valid = 1;
            break;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Frame handlers                                                     */
/* ------------------------------------------------------------------ */

static void handle_arp(const unsigned char *frame, unsigned int len) {
    if (len < ETH_HLEN + 28) {
        return;
    }
    const unsigned char *arp = frame + ETH_HLEN;
    if (rd16(arp) != 1 || rd16(arp + 2) != ETH_TYPE_IPV4 ||
        arp[4] != 6 || arp[5] != 4 || rd16(arp + 6) != 1) {
        return;
    }
    const unsigned char *sha = arp + 8;
    const unsigned char *spa = arp + 14;
    const unsigned char *tpa = arp + 24;
    if (!ip_nonzero(tpa)) {
        return;
    }
    unsigned char peer_mac[6];
    arp_mac_for(tpa, peer_mac);
    unsigned char reply[ETH_HLEN + 28];
    memset(reply, 0, sizeof(reply));
    memcpy(reply, sha, 6);
    memcpy(reply + 6, peer_mac, 6);
    wr16(reply + 12, ETH_TYPE_ARP);
    unsigned char *out = reply + ETH_HLEN;
    wr16(out, 1);
    wr16(out + 2, ETH_TYPE_IPV4);
    out[4] = 6;
    out[5] = 4;
    wr16(out + 6, 2);
    memcpy(out + 8, peer_mac, 6);
    memcpy(out + 14, tpa, 4);
    memcpy(out + 18, sha, 6);
    memcpy(out + 24, spa, 4);
    queue_frame(reply, (unsigned int)sizeof(reply));
}

static void handle_dhcp(const unsigned char *ip, unsigned int ip_len) {
    unsigned int ihl = (unsigned int)(ip[0] & 0x0fU) * 4U;
    if (ihl < 20 || ip_len < ihl + 8 + 240) {
        return;
    }
    const unsigned char *udp = ip + ihl;
    unsigned short sport = rd16(udp);
    unsigned short dport = rd16(udp + 2);
    if (sport != 68 || dport != 67) {
        return;
    }
    const unsigned char *dhcp = udp + 8;
    unsigned int dhcp_len = ip_len - ihl - 8;
    if (dhcp[0] != 1 || rd32(dhcp + 236) != 0x63825363U) {
        return;
    }
    unsigned char msg_type = 0;
    unsigned int i = 240;
    while (i < dhcp_len) {
        unsigned char code = dhcp[i++];
        if (code == 0) {
            continue;
        }
        if (code == 255) {
            break;
        }
        if (i >= dhcp_len) {
            break;
        }
        unsigned char olen = dhcp[i++];
        if (i + olen > dhcp_len) {
            break;
        }
        if (code == 53 && olen >= 1) {
            msg_type = dhcp[i];
        }
        i += olen;
    }
    if (msg_type != 1 && msg_type != 3) {
        return;
    }
    unsigned char reply_type = (msg_type == 1) ? 2 : 5;
    unsigned char out[NET_SIM_FRAME_MAX];
    memset(out, 0, sizeof(out));
    const unsigned int dhcp_out_len = 300;
    unsigned int total = ETH_HLEN + 20 + 8 + dhcp_out_len;
    if (total > sizeof(out)) {
        return;
    }
    static const unsigned char bcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    memcpy(out, bcast, 6);
    memcpy(out + 6, g_host.mac, 6);
    wr16(out + 12, ETH_TYPE_IPV4);
    unsigned char *ipout = out + ETH_HLEN;
    ipout[0] = 0x45;
    wr16(ipout + 2, (unsigned short)(20 + 8 + dhcp_out_len));
    wr16(ipout + 4, g_ip_id++);
    ipout[8] = 64;
    ipout[9] = IP_PROTO_UDP;
    memcpy(ipout + 12, g_host.ip, 4);
    memset(ipout + 16, 0xff, 4);
    wr16(ipout + 10, csum16(ipout, 20));

    unsigned char *udpout = ipout + 20;
    wr16(udpout, 67);
    wr16(udpout + 2, 68);
    wr16(udpout + 4, (unsigned short)(8 + dhcp_out_len));
    wr16(udpout + 6, 0);

    unsigned char *dout = udpout + 8;
    dout[0] = 2;
    dout[1] = 1;
    dout[2] = 6;
    memcpy(dout + 4, dhcp + 4, 4);
    wr16(dout + 10, 0x8000);
    memcpy(dout + 16, g_host.ip, 4);
    memcpy(dout + 20, g_host.gw, 4);
    memcpy(dout + 28, dhcp + 28, 6);
    wr32(dout + 236, 0x63825363U);
    unsigned int o = 240;
    dout[o++] = 53;
    dout[o++] = 1;
    dout[o++] = reply_type;
    dout[o++] = 54;
    dout[o++] = 4;
    memcpy(dout + o, g_host.gw, 4);
    o += 4;
    dout[o++] = 51;
    dout[o++] = 4;
    wr32(dout + o, 3600);
    o += 4;
    dout[o++] = 1;
    dout[o++] = 4;
    memcpy(dout + o, g_host.mask, 4);
    o += 4;
    dout[o++] = 3;
    dout[o++] = 4;
    memcpy(dout + o, g_host.gw, 4);
    o += 4;
    dout[o++] = 6;
    dout[o++] = 4;
    memcpy(dout + o, g_host.dns, 4);
    o += 4;
    dout[o++] = 255;
    queue_frame(out, total);
}

static void handle_icmp(const unsigned char *frame, const unsigned char *ip,
                        unsigned int ip_len) {
    unsigned int ihl = (unsigned int)(ip[0] & 0x0fU) * 4U;
    if (ihl < 20 || ip_len < ihl + 8) {
        return;
    }
    const unsigned char *icmp = ip + ihl;
    if (icmp[0] != 8) {
        return;
    }
    unsigned int icmp_len = ip_len - ihl;
    unsigned int ttl = 0;
    unsigned int rtt = 0;
    if (!host_icmp_echo(ip + 16, icmp, icmp_len, &ttl, &rtt)) {
        return;
    }
    (void)rtt;
    unsigned int total = ETH_HLEN + 20 + icmp_len;
    unsigned char out[NET_SIM_FRAME_MAX];
    if (total > sizeof(out)) {
        return;
    }
    memset(out, 0, total);
    memcpy(out, g_host.mac, 6);
    unsigned char src_mac[6];
    arp_mac_for(ip + 16, src_mac);
    memcpy(out + 6, src_mac, 6);
    wr16(out + 12, ETH_TYPE_IPV4);
    unsigned char *ipout = out + ETH_HLEN;
    ipout[0] = 0x45;
    wr16(ipout + 2, (unsigned short)(20 + icmp_len));
    wr16(ipout + 4, g_ip_id++);
    ipout[8] = (unsigned char)(ttl ? ttl : 64);
    ipout[9] = IP_PROTO_ICMP;
    memcpy(ipout + 12, ip + 16, 4);
    memcpy(ipout + 16, ip + 12, 4);
    wr16(ipout + 10, csum16(ipout, 20));
    unsigned char *iout = ipout + 20;
    memcpy(iout, icmp, icmp_len);
    iout[0] = 0;
    iout[1] = 0;
    wr16(iout + 2, 0);
    wr16(iout + 2, csum16(iout, icmp_len));
    queue_frame(out, total);
}

static void handle_ipv4(const unsigned char *frame, unsigned int len) {
    if (len < ETH_HLEN + 20) {
        return;
    }
    const unsigned char *ip = frame + ETH_HLEN;
    if ((ip[0] >> 4) != 4) {
        return;
    }
    unsigned int ihl = (unsigned int)(ip[0] & 0x0fU) * 4U;
    unsigned int ip_len = rd16(ip + 2);
    unsigned int avail = len - ETH_HLEN;
    if (ihl < 20 || ip_len < ihl || ip_len > avail) {
        return;
    }
    unsigned int frag = rd16(ip + 6);
    if (frag & 0x1fffU) {
        return;
    }
    if (ip[9] == IP_PROTO_ICMP) {
        handle_icmp(frame, ip, ip_len);
    } else if (ip[9] == IP_PROTO_UDP) {
        handle_dhcp(ip, ip_len);
    }
}

/* ------------------------------------------------------------------ */
/* net.v1 API                                                         */
/* ------------------------------------------------------------------ */

int net_open(const char *name) {
    (void)name;
    host_net_query();
    for (int i = 0; i < NET_SIM_HANDLES; i++) {
        if (!g_used[i]) {
            g_used[i] = 1;
            if (g_open_count == 0) {
                g_rx_head = 0;
                g_rx_tail = 0;
                g_rx_count = 0;
                g_tx_frames = 0;
                g_rx_frames = 0;
                g_ip_id = 1;
            }
            g_open_count++;
            return i;
        }
    }
    return -12;
}

int net_close(int dev) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev]) {
        return -22;
    }
    g_used[dev] = 0;
    if (g_open_count > 0) {
        g_open_count--;
    }
    return 0;
}

int net_mac(int dev, unsigned char *buf) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev] || !buf) {
        return -22;
    }
    host_net_query();
    memcpy(buf, g_host.mac, 6);
    return 0;
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev]) {
        return -22;
    }
    if (speed_mbps) {
        *speed_mbps = 100;
    }
    if (duplex) {
        *duplex = 1;
    }
    return 1;
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev]) {
        return -22;
    }
    if (count > 0 && !info) {
        return -22;
    }
    host_net_query();
    unsigned int values[4];
    memcpy(&values[0], g_host.ip, 4);
    memcpy(&values[1], g_host.mask, 4);
    memcpy(&values[2], g_host.gw, 4);
    values[3] = 1;
    unsigned int n = count < 4 ? count : 4;
    for (unsigned int i = 0; i < n; i++) {
        info[i] = values[i];
    }
    return (int)n;
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev]) {
        return -22;
    }
    if (!buf) {
        return -22;
    }
    if (g_rx_count == 0) {
        return 0;
    }
    unsigned int flen = g_rx_len[g_rx_tail];
    if (flen > len) {
        flen = len;
    }
    memcpy(buf, g_rx[g_rx_tail], flen);
    g_rx_tail = (g_rx_tail + 1) % NET_SIM_RXQ;
    g_rx_count--;
    return (int)flen;
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev]) {
        return -22;
    }
    if (!buf || len < ETH_HLEN || len > NET_SIM_FRAME_MAX) {
        return -22;
    }
    g_tx_frames++;
    unsigned short type = rd16(buf + 12);
    if (type == ETH_TYPE_ARP) {
        handle_arp(buf, len);
    } else if (type == ETH_TYPE_IPV4) {
        handle_ipv4(buf, len);
    }
    return (int)len;
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    if (dev < 0 || dev >= NET_SIM_HANDLES || !g_used[dev]) {
        return -22;
    }
    if (count > 0 && !stats) {
        return -22;
    }
    if (count > 0) {
        stats[0] = g_tx_frames;
    }
    if (count > 1) {
        stats[1] = g_rx_frames;
    }
    if (count > 2) {
        stats[2] = (unsigned int)g_rx_count;
    }
    unsigned int n = count < 3 ? count : 3;
    return (int)n;
}
