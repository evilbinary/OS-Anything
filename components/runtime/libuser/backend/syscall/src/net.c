/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * libuser net.v1 syscall backend.  Baremetal kernels forward these calls to
 * the linked net.v1 driver; profiles without a driver return ENOSYS.
 */

#include "net.h"
#include "libuser.h"

int net_open(const char *name) {
    return (int)oa_syscall(OA_SYS_NET_OPEN, (long)name);
}

int net_close(int dev) {
    return (int)oa_syscall(OA_SYS_NET_CLOSE, dev);
}

int net_mac(int dev, unsigned char *buf) {
    return (int)oa_syscall3(OA_SYS_NET_MAC, dev, (long)buf, 0);
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    return (int)oa_syscall3(OA_SYS_NET_LINK, dev,
                            (long)speed_mbps, (long)duplex);
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    return (int)oa_syscall3(OA_SYS_NET_INFO, dev, (long)info,
                            (long)count);
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    return (int)oa_syscall3(OA_SYS_NET_READ, dev, (long)buf, (long)len);
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    return (int)oa_syscall3(OA_SYS_NET_WRITE, dev, (long)buf,
                            (long)len);
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    return (int)oa_syscall3(OA_SYS_NET_STATS, dev, (long)stats,
                            (long)count);
}
