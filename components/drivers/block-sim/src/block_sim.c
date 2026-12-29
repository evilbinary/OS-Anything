/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host in-memory block device.  The simulated OS image attaches a real
 * disk image (OAFS2/ext2) produced by the build; VFS/block filesystem
 * components read and write the image through the normal block.v1 API.
 */

#include "block.h"

#include <stdio.h>

#define SIM_BLOCK_SECTORS 8192UL
#define SIM_BLOCK_COUNT 1

static unsigned char g_disk[SIM_BLOCK_SECTORS * OA_BLOCK_SECTOR_SIZE];
static unsigned long g_sectors = 4096UL;
static int g_open[SIM_BLOCK_COUNT];

void block_sim_attach(const unsigned char *image, unsigned long size) {
    if (!image) {
        return;
    }
    unsigned long copy = size;
    if (copy > sizeof(g_disk)) {
        copy = sizeof(g_disk);
    }
    for (unsigned long i = 0; i < copy; i++) {
        g_disk[i] = image[i];
    }
    unsigned long used_sectors =
        (copy + OA_BLOCK_SECTOR_SIZE - 1) / OA_BLOCK_SECTOR_SIZE;
    if (used_sectors > SIM_BLOCK_SECTORS) {
        return;
    }
    for (unsigned long i = copy; i < sizeof(g_disk); i++) {
        g_disk[i] = 0;
    }
    /* Expose the full zero-backed in-memory disk so writable OAFS2/ext2
     * images have free blocks after the packed build-time payloads. */
    g_sectors = SIM_BLOCK_SECTORS;
}

int block_open(const char *name) {
    (void)name;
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
    const unsigned char *src = g_disk + lba * OA_BLOCK_SECTOR_SIZE;
    for (unsigned long i = 0; i < (unsigned long)count * OA_BLOCK_SECTOR_SIZE; i++) {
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
    unsigned char *dst = g_disk + lba * OA_BLOCK_SECTOR_SIZE;
    for (unsigned long i = 0; i < (unsigned long)count * OA_BLOCK_SECTOR_SIZE; i++) {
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

int block_sim_dump(const char *path) {
    if (!path || !path[0]) {
        return -22;
    }
    FILE *fp = fopen(path, "wb");
    if (!fp) {
        return -5;
    }
    size_t total = (size_t)g_sectors * OA_BLOCK_SECTOR_SIZE;
    size_t written = fwrite(g_disk, 1, total, fp);
    int close_rc = fclose(fp);
    return (written == total && close_rc == 0) ? 0 : -5;
}
