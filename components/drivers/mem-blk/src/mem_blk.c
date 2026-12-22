/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Read-only block.v1 backend backed by a preloaded guest RAM image.  The
 * profile attaches the OA-FS2 model image with QEMU's generic loader device
 * at MEM_BLK_BASE; oa_boot_reserve_ram() keeps pmm away from the image before
 * the allocator hands out pages.
 */

#include "block_ops.h"
#include "pmm.h"

void *memcpy(void *dst, const void *src, unsigned long n);

#define MEM_BLK_BASE 0x14000000UL
#define MEM_BLK_SIZE 0x29000000UL
#define MEM_BLK_SECTOR 512UL
#define MEM_BLK_CAPACITY (MEM_BLK_SIZE / MEM_BLK_SECTOR)

#define MEM_BLK_HANDLES 4
static int g_handles[MEM_BLK_HANDLES];

void oa_boot_reserve_ram(void) {
    pmm_reserve_range(MEM_BLK_BASE, MEM_BLK_SIZE);
}

int block_open(const char *name) {
    (void)name;
    for (int i = 0; i < MEM_BLK_HANDLES; i++) {
        if (!g_handles[i]) {
            g_handles[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (dev < 0 || dev >= MEM_BLK_HANDLES || !g_handles[dev]) {
        return -22;
    }
    g_handles[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return dev >= 0 && dev < MEM_BLK_HANDLES && g_handles[dev]
               ? MEM_BLK_CAPACITY
               : 0;
}

int block_read(int dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (dev < 0 || dev >= MEM_BLK_HANDLES || !g_handles[dev] || !buf ||
        count == 0 || lba >= MEM_BLK_CAPACITY ||
        count > MEM_BLK_CAPACITY - lba) {
        return -22;
    }
    const unsigned char *src =
        (const unsigned char *)(unsigned long)(MEM_BLK_BASE + lba * MEM_BLK_SECTOR);
    unsigned long bytes = (unsigned long)count * MEM_BLK_SECTOR;
    memcpy(buf, src, bytes);
    return 0;
}

int block_write(int dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    (void)dev;
    (void)lba;
    (void)count;
    (void)buf;
    return -1;
}

int block_flush(int dev) {
    return dev >= 0 && dev < MEM_BLK_HANDLES && g_handles[dev] ? 0 : -22;
}
