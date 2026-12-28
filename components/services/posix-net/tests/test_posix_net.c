/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host unit test for the posix.net.v1 feature module.  It verifies user-copy
 * argument handling and forwarding to the public net.v1 functions.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "net.h"
#include "posix_net.h"
#include "usercopy.h"
static int g_failures;

static unsigned char g_mac[6] = {0x52, 0x54, 0x00, 0x11, 0x22, 0x33};
static char g_last_name[64];
static int g_have_name;
static int g_closed;
static int g_link_up = 1;
static unsigned char g_rx_frame[OA_NET_FRAME_MAX];
static unsigned int g_rx_len;
static unsigned char g_tx_frame[OA_NET_FRAME_MAX];
static unsigned int g_tx_len;

#if defined(_WIN32)
#define FAKE_USER_BASE ((void *)0x10000000UL)
#define FAKE_USER_SIZE 65536U
static unsigned char *g_fake_user;
static int fake_user_init(void) {
    g_fake_user = (unsigned char *)VirtualAlloc(
        FAKE_USER_BASE, FAKE_USER_SIZE, MEM_RESERVE | MEM_COMMIT,
        PAGE_READWRITE);
    return g_fake_user != 0;
}
#else
static unsigned char g_fake_user_buf[65536] __attribute__((aligned(4096)));
static unsigned char *g_fake_user;
static int fake_user_init(void) {
    g_fake_user = g_fake_user_buf;
    return 1;
}
#endif

static void *fake_user(unsigned long offset) {
    return g_fake_user + offset;
}

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)


int user_range_ok(const void *ptr, unsigned long len) {
    (void)len;
    return (uintptr_t)ptr >= 0x10000U;
}

int copy_from_user(void *dst, const void *src, unsigned long len) {
    if (!dst || (uintptr_t)src < 0x10000U) {
        return -14;
    }
    memcpy(dst, src, len);
    return 0;
}

int copy_to_user(void *dst, const void *src, unsigned long len) {
    if (!dst || (uintptr_t)dst < 0x10000U) {
        return -14;
    }
    memcpy(dst, src, len);
    return 0;
}

int net_open(const char *name) {
    g_have_name = name != 0;
    g_last_name[0] = 0;
    if (name) {
        unsigned int i = 0;
        for (; name[i] && i + 1 < sizeof(g_last_name); i++) {
            g_last_name[i] = name[i];
        }
        g_last_name[i] = 0;
    }
    return 7;
}

int net_close(int dev) {
    if (dev != 7) {
        return -22;
    }
    g_closed = 1;
    return 0;
}

int net_mac(int dev, unsigned char *buf) {
    if (dev != 7 || !buf) {
        return -22;
    }
    memcpy(buf, g_mac, 6);
    return 0;
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    if (dev != 7) {
        return -22;
    }
    if (speed_mbps) {
        *speed_mbps = 1000;
    }
    if (duplex) {
        *duplex = 1;
    }
    return g_link_up;
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    if (dev != 7 || (!info && count != 0)) {
        return -22;
    }
    unsigned int n = count < 12 ? count : 12;
    for (unsigned int i = 0; i < n; i++) {
        info[i] = 100 + i;
    }
    return (int)n;
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    if (dev != 7 || !buf || len == 0) {
        return -22;
    }
    unsigned int n = g_rx_len < len ? g_rx_len : len;
    memcpy(buf, g_rx_frame, n);
    g_rx_len -= n;
    return (int)n;
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    if (dev != 7 || !buf || len == 0) {
        return -22;
    }
    memcpy(g_tx_frame, buf, len);
    g_tx_len = len;
    return (int)len;
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    if (dev != 7 || (!stats && count != 0)) {
        return -22;
    }
    unsigned int n = count < 5 ? count : 5;
    for (unsigned int i = 0; i < n; i++) {
        stats[i] = 10 + i;
    }
    return (int)n;
}

typedef long (*net_handler_t)(long, long, long, long, long, long);

static long call(net_handler_t fn, long a0, long a1, long a2) {
    return fn(a0, a1, a2, 0, 0, 0);
}

static void test_open_close(void) {
    char *name = (char *)fake_user(0);
    strcpy(name, "net0");
    CHECK(call(posix_net_open, (long)name, 0, 0) == 7);
    CHECK(g_have_name == 1);
    CHECK(strcmp(g_last_name, "net0") == 0);
    CHECK(call(posix_net_open, 0, 0, 0) == 7);
    CHECK(g_have_name == 0);
    CHECK(call(posix_net_open, 0x10, 0, 0) == -14);
    name[0] = 0;
    CHECK(call(posix_net_open, (long)name, 0, 0) == 7);
    CHECK(g_have_name == 1 && g_last_name[0] == 0);

    g_closed = 0;
    CHECK(call(posix_net_close, 7, 0, 0) == 0);
    CHECK(g_closed == 1);
    CHECK(call(posix_net_close, 8, 0, 0) == -22);
}

static void test_link_and_mac(void) {
    unsigned char *mac = (unsigned char *)fake_user(64);
    unsigned int *info = (unsigned int *)fake_user(512);
    unsigned int *speed = (unsigned int *)fake_user(128);
    unsigned int *duplex = (unsigned int *)fake_user(160);

    CHECK(call(posix_net_mac, 7, (long)mac, 0) == 0);
    CHECK(memcmp(mac, g_mac, 6) == 0);
    CHECK(call(posix_net_mac, 8, (long)mac, 0) == -22);
    CHECK(call(posix_net_mac, 7, 0, 0) == -22);
    CHECK(call(posix_net_mac, 7, 0x10, 0) == -14);

    *speed = 0;
    *duplex = 0;
    CHECK(call(posix_net_link, 7, (long)speed, (long)duplex) == 1);
    CHECK(*speed == 1000 && *duplex == 1);
    *duplex = 0;
    CHECK(call(posix_net_link, 7, 0, (long)duplex) == 1);
    CHECK(*duplex == 1);
    CHECK(call(posix_net_link, 7, 0x10, 0) == -14);
    CHECK(call(posix_net_link, 8, 0, 0) == -22);

    CHECK(call(posix_net_info, 7, (long)info, 12) == 12);
    CHECK(info[0] == 100 && info[11] == 111);
    CHECK(call(posix_net_info, 7, (long)info, 4) == 4);
    CHECK(call(posix_net_info, 7, 0, 0) == 0);
    CHECK(call(posix_net_info, 7, 0, 1) == -22);
    CHECK(call(posix_net_info, 7, 0x10, 1) == -14);
    CHECK(call(posix_net_info, 7, (long)info, -1) == -22);
    CHECK(call(posix_net_info, 7, (long)info, 99) == 12);
    CHECK(info[11] == 111);
}

static void test_frames_and_stats(void) {
    unsigned char *rx = (unsigned char *)fake_user(2048);
    unsigned char *tx = (unsigned char *)fake_user(4096);
    unsigned int *stats = (unsigned int *)fake_user(1024);

    for (unsigned int i = 0; i < 64; i++) {
        tx[i] = (unsigned char)(i + 1);
        g_rx_frame[i] = (unsigned char)(0xf0 - i);
    }
    g_rx_len = 60;

    CHECK(call(posix_net_read, 7, (long)rx, 60) == 60);
    CHECK(memcmp(rx, g_rx_frame, 60) == 0);
    CHECK(g_rx_len == 0);
    CHECK(call(posix_net_read, 7, 0x10, 60) == -14);
    CHECK(call(posix_net_read, 7, (long)rx, 0) == -22);
    CHECK(call(posix_net_read, 7, (long)rx,
               (long)OA_NET_FRAME_MAX + 1) == -22);

    CHECK(call(posix_net_write, 7, (long)tx, 64) == 64);
    CHECK(g_tx_len == 64);
    CHECK(memcmp(g_tx_frame, tx, 64) == 0);
    CHECK(call(posix_net_write, 7, 0x10, 64) == -14);
    CHECK(call(posix_net_write, 7, (long)tx, 0) == -22);
    CHECK(call(posix_net_write, 7, (long)tx,
               (long)OA_NET_FRAME_MAX + 1) == -22);
    CHECK(call(posix_net_write, 8, (long)tx, 64) == -22);

    CHECK(call(posix_net_stats, 7, (long)stats, 5) == 5);
    CHECK(stats[0] == 10 && stats[4] == 14);
    CHECK(call(posix_net_stats, 7, 0, 0) == 0);
    CHECK(call(posix_net_stats, 7, 0, 1) == -22);
    CHECK(call(posix_net_stats, 7, 0x10, 1) == -14);
    CHECK(call(posix_net_stats, 7, (long)stats, -1) == -22);
    CHECK(call(posix_net_stats, 7, (long)stats, 99) == 5);
}

int main(void) {
    if (!fake_user_init()) {
        fprintf(stderr, "posix-net test: fake user memory unavailable\n");
        return 1;
    }
    test_open_close();
    test_link_and_mac();
    test_frames_and_stats();
    if (g_failures) {
        fprintf(stderr, "posix-net test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("posix-net test: ok\n");
    return 0;
}
