/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly in-memory block device.  The disk image lives at a fixed
 * address inside linear memory (0x07000000..0x07400000) so it does not
 * consume the module's static data window.
 */

#include "block.h"
#include "block_wasm.h"

#define SIM_BLOCK_SECTORS 8192UL
#define SIM_BLOCK_COUNT 1
#define SIM_BLOCK_BASE 0x07000000UL

static unsigned char *g_disk;
static unsigned long g_sectors = 4096UL;
static int g_open[SIM_BLOCK_COUNT];

static unsigned char *disk_base(void) {
    if (!g_disk) {
        g_disk = (unsigned char *)SIM_BLOCK_BASE;
    }
    return g_disk;
}

void block_wasm_attach(const unsigned char *image, unsigned long offset,
                       unsigned long size) {
    if (!image) {
        return;
    }
    unsigned char *disk = disk_base();
    unsigned long cap = SIM_BLOCK_SECTORS * OA_BLOCK_SECTOR_SIZE;
    if (offset >= cap) {
        return;
    }
    unsigned long copy = size;
    if (copy > cap - offset) {
        copy = cap - offset;
    }
    for (unsigned long i = 0; i < cap; i++) {
        disk[i] = 0;
    }
    for (unsigned long i = 0; i < copy; i++) {
        disk[offset + i] = image[i];
    }
    /* Expose the full zero-backed in-memory disk so writable OAFS2 images
     * have free blocks after the packed build-time payloads. */
    g_sectors = SIM_BLOCK_SECTORS;
}

int block_open(const char *name) {
    (void)name;
    disk_base();
    for (int i = 0; i < SIM_BLOCK_COUNT; i++) {
        if (!g_open[i]) {
            g_open[i] = 1;
            return i;
        }
    }
    return 0;
}

int block_close(int dev) {
    if (dev < 0 || dev >= SIM_BLOCK_COUNT) {
        return -22;
    }
    g_open[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    if (dev < 0 || dev >= SIM_BLOCK_COUNT) {
        return 0;
    }
    return (unsigned long long)g_sectors;
}

int block_read(int dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (dev < 0 || dev >= SIM_BLOCK_COUNT || !buf) {
        return -22;
    }
    if (lba + count > g_sectors) {
        return -5;
    }
    const unsigned char *src =
        disk_base() + lba * OA_BLOCK_SECTOR_SIZE;
    for (unsigned long i = 0;
         i < (unsigned long)count * OA_BLOCK_SECTOR_SIZE; i++) {
        buf[i] = src[i];
    }
    return 0;
}

int block_write(int dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    if (dev < 0 || dev >= SIM_BLOCK_COUNT || !buf) {
        return -22;
    }
    if (lba + count > g_sectors) {
        return -5;
    }
    unsigned char *dst = disk_base() + lba * OA_BLOCK_SECTOR_SIZE;
    for (unsigned long i = 0;
         i < (unsigned long)count * OA_BLOCK_SECTOR_SIZE; i++) {
        dst[i] = buf[i];
    }
    return 0;
}

int block_flush(int dev) {
    if (dev < 0 || dev >= SIM_BLOCK_COUNT) {
        return -22;
    }
    return 0;
}
