/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Standard musl libc + POSIX socket ICMP echo command.  The network driver
 * is provided by the lwIP raw socket provider; this application only uses
 * socket/sendto/recvfrom/poll/getsockname and standard C library calls.
 */

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/ip_icmp.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define PING_ID 0xAFAFU
#define PING_DATA_LEN 32U
#define PING_DEFAULT_COUNT 4U
#define PING_MAX_COUNT 32U
#define PING_TIMEOUT_MS 2000U
#define PING_INTERVAL_MS 200U
#define PING_DHCP_TIMEOUT_MS 15000U

static long long now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void sleep_ms(unsigned int ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000U);
    ts.tv_nsec = (long)((ms % 1000U) * 1000000UL);
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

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

static int parse_args(int argc, char **argv, struct in_addr *target,
                      unsigned int *count) {
    const char *host = NULL;
    unsigned int c = PING_DEFAULT_COUNT;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) {
            c = parse_u32(argv[++i], 0);
            if (c == 0) {
                return -22;
            }
            if (c > PING_MAX_COUNT) {
                c = PING_MAX_COUNT;
            }
        } else if (strcmp(argv[i], "-h") == 0 ||
                   strcmp(argv[i], "--help") == 0) {
            return 1;
        } else if (argv[i][0] == '-') {
            return -22;
        } else if (host) {
            return -22;
        } else {
            host = argv[i];
        }
    }
    if (!host || inet_aton(host, target) == 0) {
        return -22;
    }
    *count = c;
    return 0;
}

static uint16_t icmp_checksum(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    while (len > 1) {
        sum += ((uint32_t)p[0] << 8) | (uint32_t)p[1];
        p += 2;
        len -= 2;
    }
    if (len) {
        sum += (uint32_t)p[0] << 8;
    }
    while (sum >> 16) {
        sum = (sum & 0xffffU) + (sum >> 16);
    }
    return (uint16_t)(~sum);
}

static void prepare_echo(struct icmphdr *icmp, size_t len, uint16_t seq) {
    memset(icmp, 0, len);
    icmp->type = ICMP_ECHO;
    icmp->code = 0;
    icmp->checksum = 0;
    icmp->un.echo.id = htons(PING_ID);
    icmp->un.echo.sequence = htons(seq);
    uint8_t *data = (uint8_t *)(icmp + 1);
    size_t data_len = len > sizeof(*icmp) ? len - sizeof(*icmp) : 0;
    for (size_t i = 0; i < data_len; i++) {
        data[i] = (uint8_t)i;
    }
    icmp->checksum = htons(icmp_checksum(icmp, len));
}

static int wait_network(int fd) {
    long long start = now_ms();
    for (;;) {
        struct sockaddr_in local;
        socklen_t len = sizeof(local);
        memset(&local, 0, sizeof(local));
        if (getsockname(fd, (struct sockaddr *)&local, &len) != 0) {
            printf("[ping-musl] getsockname failed: %s\n", strerror(errno));
            return -1;
        }
        if (local.sin_family == AF_INET && local.sin_addr.s_addr != 0) {
            char ip[32];
            if (!inet_ntop(AF_INET, &local.sin_addr, ip, sizeof(ip))) {
                strcpy(ip, "0.0.0.0");
            }
            printf("[ping-musl] local %s\n", ip);
            fflush(stdout);
            return 0;
        }
        if (now_ms() - start >= PING_DHCP_TIMEOUT_MS) {
            printf("[ping-musl] network timeout\n");
            return -1;
        }
        sleep_ms(10);
    }
}

static int send_echo(int fd, const struct sockaddr_in *target, uint16_t seq) {
    uint8_t packet[sizeof(struct icmphdr) + PING_DATA_LEN];
    prepare_echo((struct icmphdr *)packet, sizeof(packet), seq);
    ssize_t rc = sendto(fd, packet, sizeof(packet), 0,
                        (const struct sockaddr *)target, sizeof(*target));
    if (rc != (ssize_t)sizeof(packet)) {
        return -1;
    }
    return 0;
}

static int recv_reply(int fd, uint16_t seq, int *ttl, int *bytes,
                      char *from, size_t from_cap, long long *elapsed_out) {
    long long start = now_ms();
    uint8_t packet[1600];
    for (;;) {
        long long elapsed = now_ms() - start;
        if (elapsed >= (long long)PING_TIMEOUT_MS) {
            return 0;
        }
        int wait = (int)((long long)PING_TIMEOUT_MS - elapsed);
        if (wait > 50) {
            wait = 50;
        }
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, wait);
        if (pr < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (pr == 0) {
            continue;
        }
        if (!(pfd.revents & POLLIN)) {
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                return -1;
            }
            continue;
        }
        struct sockaddr_in src;
        socklen_t src_len = sizeof(src);
        memset(&src, 0, sizeof(src));
        ssize_t n = recvfrom(fd, packet, sizeof(packet), MSG_DONTWAIT,
                             (struct sockaddr *)&src, &src_len);
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR) {
                continue;
            }
            return -1;
        }
        if (n < 20) {
            continue;
        }
        unsigned int ihl = (unsigned int)(packet[0] & 0x0fU) * 4U;
        if (ihl < 20 || n < (ssize_t)(ihl + sizeof(struct icmphdr))) {
            continue;
        }
        const struct icmphdr *icmp =
            (const struct icmphdr *)(packet + ihl);
        if (icmp->type != ICMP_ECHOREPLY) {
            continue;
        }
        if (ntohs(icmp->un.echo.id) != PING_ID ||
            ntohs(icmp->un.echo.sequence) != seq) {
            continue;
        }
        *ttl = (int)packet[8];
        *bytes = (int)(n - (ssize_t)ihl);
        if (!inet_ntop(AF_INET, packet + 12, from, from_cap)) {
            strcpy(from, "0.0.0.0");
        }
        *elapsed_out = now_ms() - start;
        return 1;
    }
}

int main(int argc, char **argv) {
    struct in_addr target;
    unsigned int count = PING_DEFAULT_COUNT;
    int prc = parse_args(argc, argv, &target, &count);
    if (prc == 1) {
        printf("usage: ping-musl [-c count] <ipv4>\n");
        return 0;
    }
    if (prc != 0) {
        printf("usage: ping-musl [-c count] <ipv4>\n");
        return 2;
    }

    int fd = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
    if (fd < 0) {
        printf("[ping-musl] socket failed: %s\n", strerror(errno));
        return 1;
    }
    if (wait_network(fd) != 0) {
        close(fd);
        return 1;
    }

    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = 0;
    dst.sin_addr = target;
    char target_text[32];
    if (!inet_ntop(AF_INET, &target, target_text, sizeof(target_text))) {
        strcpy(target_text, "0.0.0.0");
    }
    printf("[ping-musl] PING %s (%s) 32 data bytes\n",
           target_text, target_text);
    fflush(stdout);

    unsigned int sent = 0;
    unsigned int received = 0;
    for (unsigned int i = 1; i <= count; i++) {
        int rc = send_echo(fd, &dst, (uint16_t)i);
        sent++;
        if (rc != 0) {
            printf("[ping-musl] send failed: %s\n", strerror(errno));
            continue;
        }
        int ttl = 0;
        int bytes = 0;
        long long elapsed = 0;
        char from[32];
        from[0] = 0;
        int rr = recv_reply(fd, (uint16_t)i, &ttl, &bytes, from,
                            sizeof(from), &elapsed);
        if (rr > 0) {
            printf("[ping-musl] %d bytes from %s: icmp_seq=%u ttl=%d time=%lld ms\n",
                   bytes, from, i, ttl, elapsed);
            received++;
        } else if (rr == 0) {
            printf("[ping-musl] request timeout icmp_seq=%u\n", i);
        } else {
            printf("[ping-musl] recv error: %s\n", strerror(errno));
        }
        fflush(stdout);
        if (i < count) {
            sleep_ms(PING_INTERVAL_MS);
        }
    }

    unsigned int loss = sent ? ((sent - received) * 100U) / sent : 100U;
    printf("[ping-musl] %u packets transmitted, %u received, %u%% packet loss\n",
           sent, received, loss);
    printf("[ping-musl] done\n");
    fflush(stdout);
    close(fd);
    return received > 0 ? 0 : 1;
}
