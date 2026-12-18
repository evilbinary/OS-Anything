/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * libuser net.v1 facade for backends without a microkernel net service.
 */

#include "net.h"

#ifndef OA_NET_ENOSYS
#define OA_NET_ENOSYS (-95)
#endif

int net_open(const char *name) {
    (void)name;
    return OA_NET_ENOSYS;
}

int net_close(int dev) {
    (void)dev;
    return OA_NET_ENOSYS;
}

int net_mac(int dev, unsigned char *buf) {
    (void)dev;
    (void)buf;
    return OA_NET_ENOSYS;
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    (void)dev;
    (void)speed_mbps;
    (void)duplex;
    return OA_NET_ENOSYS;
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    (void)dev;
    (void)info;
    (void)count;
    return OA_NET_ENOSYS;
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    (void)dev;
    (void)buf;
    (void)len;
    return OA_NET_ENOSYS;
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    (void)dev;
    (void)buf;
    (void)len;
    return OA_NET_ENOSYS;
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    (void)dev;
    (void)stats;
    (void)count;
    return OA_NET_ENOSYS;
}
