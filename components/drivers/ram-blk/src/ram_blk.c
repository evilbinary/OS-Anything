/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Tiny RAM-backed block.v1 provider for profiles without a disk controller.
 * The VFS still owns its ramfs and ignores invalid on-disk filesystems, so a
 * small zeroed disk lets the normal VFS/block binding path initialize.
 */

#include "block_ops.h"

#define RAM_BLK_SECTORS 512U
#define RAM_BLK_BYTES (RAM_BLK_SECTORS * 512U)
#define RAM_BLK_DEVICES 2

static unsigned char g_disk[RAM_BLK_DEVICES][RAM_BLK_BYTES];
static int g_ram_ops_ready;

static int ram_blk_init_instance(int instance) {
    if (instance < 0 || instance >= RAM_BLK_DEVICES) {
        return -22;
    }
    if (!g_ram_ops_ready) {
        for (unsigned long i = 0; i < sizeof(g_disk); i++) {
            ((unsigned char *)g_disk)[i] = 0;
        }
        g_ram_ops_ready = 1;
    }
    return 0;
}

static unsigned long long ram_blk_capacity_instance(int instance) {
    if (instance < 0 || instance >= RAM_BLK_DEVICES) {
        return 0;
    }
    return RAM_BLK_SECTORS;
}

static int ram_blk_check(int instance, unsigned long long lba,
                         unsigned int count) {
    if (instance < 0 || instance >= RAM_BLK_DEVICES || count == 0) {
        return -22;
    }
    if (lba >= RAM_BLK_SECTORS || count > RAM_BLK_SECTORS - lba) {
        return -22;
    }
    return 0;
}

static int ram_blk_read(int instance, unsigned long long lba,
                        unsigned int count, unsigned char *buf) {
    if (!buf || ram_blk_check(instance, lba, count) != 0) {
        return -22;
    }
    const unsigned char *src = &g_disk[instance][lba * 512ULL];
    unsigned long bytes = (unsigned long)count * 512UL;
    for (unsigned long i = 0; i < bytes; i++) {
        buf[i] = src[i];
    }
    return 0;
}

static int ram_blk_write(int instance, unsigned long long lba,
                         unsigned int count, const unsigned char *buf) {
    if (!buf || ram_blk_check(instance, lba, count) != 0) {
        return -22;
    }
    unsigned char *dst = &g_disk[instance][lba * 512ULL];
    unsigned long bytes = (unsigned long)count * 512UL;
    for (unsigned long i = 0; i < bytes; i++) {
        dst[i] = buf[i];
    }
    return 0;
}

static int ram_blk_flush(int instance) {
    return instance >= 0 && instance < RAM_BLK_DEVICES ? 0 : -22;
}

const oa_block_ops_t ram_blk_ops = {
    .init = ram_blk_init_instance,
    .capacity = ram_blk_capacity_instance,
    .read = ram_blk_read,
    .write = ram_blk_write,
    .flush = ram_blk_flush,
};

#ifndef OA_BLOCK_OPS_ONLY
/* Legacy single-device adapter used when the kernel/domain links vfs and its
 * filesystem backends directly instead of through the libuser block client. */
static int g_ram_handles[4];

int block_open(const char *name) {
    (void)name;
    if (ram_blk_init_instance(0) != 0) {
        return -2;
    }
    for (int i = 0; i < 4; i++) {
        if (g_ram_handles[i] == 0) {
            g_ram_handles[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (dev < 0 || dev >= 4 || g_ram_handles[dev] == 0) {
        return -22;
    }
    g_ram_handles[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return dev >= 0 && dev < 4 ? ram_blk_capacity_instance(0) : 0;
}

int block_read(int dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    return dev >= 0 && dev < 4 ? ram_blk_read(0, lba, count, buf) : -22;
}

int block_write(int dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    return dev >= 0 && dev < 4 ? ram_blk_write(0, lba, count, buf) : -22;
}

int block_flush(int dev) {
    return dev >= 0 && dev < 4 ? 0 : -22;
}
#endif
