/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * net.v1 adapter for the WebAssembly web runtime.  Host imports live only
 * in this low-level driver.  The JS host implements them with the real host
 * network stack where available (Node) or honestly returns -ENOSYS where raw
 * NIC access is impossible (browser); no gateway/DHCP/ICMP replies are faked
 * here.  Browser ping-musl uses lwIP loopback inside the user process.
 */

#include "net.h"

extern long oa_host_net_open(const char *name)
    __attribute__((import_module("oa"), import_name("net_open")));
extern long oa_host_net_close(int dev)
    __attribute__((import_module("oa"), import_name("net_close")));
extern long oa_host_net_mac(int dev, unsigned char *buf)
    __attribute__((import_module("oa"), import_name("net_mac")));
extern long oa_host_net_link(int dev, unsigned int *speed_mbps,
                             unsigned int *duplex)
    __attribute__((import_module("oa"), import_name("net_link")));
extern long oa_host_net_info(int dev, unsigned int *info, unsigned int count)
    __attribute__((import_module("oa"), import_name("net_info")));
extern long oa_host_net_read(int dev, unsigned char *buf, unsigned int len)
    __attribute__((import_module("oa"), import_name("net_read")));
extern long oa_host_net_write(int dev, const unsigned char *buf,
                              unsigned int len)
    __attribute__((import_module("oa"), import_name("net_write")));
extern long oa_host_net_stats(int dev, unsigned int *stats, unsigned int count)
    __attribute__((import_module("oa"), import_name("net_stats")));

int net_open(const char *name) {
    return (int)oa_host_net_open(name);
}

int net_close(int dev) {
    return (int)oa_host_net_close(dev);
}

int net_mac(int dev, unsigned char *buf) {
    return (int)oa_host_net_mac(dev, buf);
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    return (int)oa_host_net_link(dev, speed_mbps, duplex);
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    return (int)oa_host_net_info(dev, info, count);
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    return (int)oa_host_net_read(dev, buf, len);
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    return (int)oa_host_net_write(dev, buf, len);
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    return (int)oa_host_net_stats(dev, stats, count);
}
