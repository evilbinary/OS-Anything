/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * posix.net.v1 implementation: converts raw net syscall arguments with
 * usercopy and forwards operations to the selected net.v1 provider.  Syscall
 * registration belongs to syscall-posix, not this component.
 */

#include "posix_net.h"
#include "net.h"
#include "usercopy.h"

/* net.v1 is optional in profiles without a NIC; when no net provider is
 * linked these resolve to NULL and the raw net syscall handlers return
 * -ENOSYS. */
extern int net_open(const char *) __attribute__((weak));
extern int net_close(int) __attribute__((weak));
extern int net_mac(int, unsigned char *) __attribute__((weak));
extern int net_link(int, unsigned int *, unsigned int *) __attribute__((weak));
extern int net_info(int, unsigned int *, unsigned int) __attribute__((weak));
extern int net_read(int, unsigned char *, unsigned int) __attribute__((weak));
extern int net_write(int, const unsigned char *, unsigned int)
    __attribute__((weak));
extern int net_stats(int, unsigned int *, unsigned int) __attribute__((weak));

#define POSIX_NET_ENOSYS (-95)

long posix_net_open(long name_ptr, long a1, long a2, long a3,
                         long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char name[64];
    const char *arg = 0;
    if (!net_open) {
        return POSIX_NET_ENOSYS;
    }
    if (name_ptr) {
        unsigned long i = 0;
        for (; i + 1 < sizeof(name); i++) {
            char c = 0;
            if (copy_from_user(&c, (const void *)(name_ptr + (long)i), 1) != 0) {
                return -14;
            }
            name[i] = c;
            if (!c) {
                break;
            }
        }
        name[sizeof(name) - 1] = 0;
        arg = name;
    }
    return net_open(arg);
}

long posix_net_close(long dev, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!net_close) {
        return POSIX_NET_ENOSYS;
    }
    return net_close((int)dev);
}

long posix_net_mac(long dev, long buf, long a2, long a3, long a4,
                        long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf) {
        return -22;
    }
    if (!net_mac) {
        return POSIX_NET_ENOSYS;
    }
    unsigned char mac[6];
    int rc = net_mac((int)dev, mac);
    if (rc < 0) {
        return rc;
    }
    if (copy_to_user((void *)buf, mac, sizeof(mac)) != 0) {
        return -14;
    }
    return 0;
}

long posix_net_link(long dev, long speed_ptr, long duplex_ptr,
                         long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (!net_link) {
        return POSIX_NET_ENOSYS;
    }
    unsigned int speed = 0;
    unsigned int duplex = 0;
    int rc = net_link((int)dev, &speed, &duplex);
    if (rc < 0) {
        return rc;
    }
    if (speed_ptr &&
        copy_to_user((void *)speed_ptr, &speed, sizeof(speed)) != 0) {
        return -14;
    }
    if (duplex_ptr &&
        copy_to_user((void *)duplex_ptr, &duplex, sizeof(duplex)) != 0) {
        return -14;
    }
    return rc;
}

long posix_net_info(long dev, long info_ptr, long count, long a3,
                         long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (count < 0 || (count > 0 && !info_ptr)) {
        return -22;
    }
    if (!net_info) {
        return POSIX_NET_ENOSYS;
    }
    if (count > 16) {
        count = 16;
    }
    unsigned int values[16];
    int rc = net_info((int)dev, values, (unsigned int)count);
    if (rc < 0) {
        return rc;
    }
    if ((long)rc > count) {
        rc = (int)count;
    }
    if (rc > 0 && copy_to_user((void *)info_ptr, values,
                               (unsigned long)rc * sizeof(unsigned int)) != 0) {
        return -14;
    }
    return rc;
}

long posix_net_read(long dev, long buf, long len, long a3, long a4,
                         long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0 || len > (long)OA_NET_FRAME_MAX) {
        return -22;
    }
    if (!user_range_ok((const void *)buf, (unsigned long)len)) {
        return -14;
    }
    if (!net_read) {
        return POSIX_NET_ENOSYS;
    }
    return net_read((int)dev, (unsigned char *)buf, (unsigned int)len);
}

long posix_net_write(long dev, long buf, long len, long a3, long a4,
                          long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0 || len > (long)OA_NET_FRAME_MAX) {
        return -22;
    }
    if (!user_range_ok((const void *)buf, (unsigned long)len)) {
        return -14;
    }
    if (!net_write) {
        return POSIX_NET_ENOSYS;
    }
    return net_write((int)dev, (const unsigned char *)buf,
                     (unsigned int)len);
}

long posix_net_stats(long dev, long stats_ptr, long count, long a3,
                          long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (count < 0 || (count > 0 && !stats_ptr)) {
        return -22;
    }
    if (!net_stats) {
        return POSIX_NET_ENOSYS;
    }
    if (count > 8) {
        count = 8;
    }
    unsigned int values[8];
    int rc = net_stats((int)dev, values, (unsigned int)count);
    if (rc < 0) {
        return rc;
    }
    if ((long)rc > count) {
        rc = (int)count;
    }
    if (rc > 0 && copy_to_user((void *)stats_ptr, values,
                               (unsigned long)rc * sizeof(unsigned int)) != 0) {
        return -14;
    }
    return rc;
}
