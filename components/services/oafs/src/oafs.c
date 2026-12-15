/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "oafs.h"
#include "block.h"

#define OAFS_MAGIC "OAFS0001"
#define OAFS_VERSION 1
#define OAFS_SECTOR_SIZE 512
#define OAFS_SUPER_LBA 0
#define OAFS_DATA_LBA 1

typedef struct {
    char magic[8];
    unsigned int version;
    unsigned int block_size;
    unsigned int payload_len;
    unsigned int reserved;
} oafs_super_t;

static int g_ready;
static block_dev_t *g_dev;
static unsigned long g_capacity;
static unsigned char g_sector[OAFS_SECTOR_SIZE] __attribute__((aligned(16)));

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static int bytes_equal(const char *a, const char *b, unsigned long n) {
    for (unsigned long i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int super_valid(const oafs_super_t *super) {
    if (!bytes_equal(super->magic, OAFS_MAGIC, 8)) {
        return 0;
    }
    if (super->version != OAFS_VERSION ||
        super->block_size != OAFS_SECTOR_SIZE) {
        return 0;
    }
    return super->payload_len <= g_capacity;
}

int oafs_init(block_dev_t *dev) {
    if (!dev) {
        return -2;
    }
    g_dev = dev;
    if (g_ready) {
        return 0;
    }
    unsigned long long sectors = block_capacity(g_dev);
    if (sectors < 2) {
        return -22;
    }
    g_capacity = (unsigned long)(sectors - 1) * OAFS_SECTOR_SIZE;

    if (block_read(g_dev, OAFS_SUPER_LBA, 1, g_sector) != 0) {
        return -5;
    }
    oafs_super_t *super = (oafs_super_t *)g_sector;
    if (!super_valid(super)) {
        memset(g_sector, 0, OAFS_SECTOR_SIZE);
        memcpy(super->magic, OAFS_MAGIC, 8);
        super->version = OAFS_VERSION;
        super->block_size = OAFS_SECTOR_SIZE;
        super->payload_len = 0;
        super->reserved = 0;
        if (block_write(g_dev, OAFS_SUPER_LBA, 1, g_sector) != 0) {
            return -5;
        }
    }
    g_ready = 1;
    return 0;
}

long oafs_load(void *buf, unsigned long len) {
    if (!g_ready || !buf) {
        return -22;
    }
    if (block_read(g_dev, OAFS_SUPER_LBA, 1, g_sector) != 0) {
        return -5;
    }
    oafs_super_t *super = (oafs_super_t *)g_sector;
    if (!super_valid(super)) {
        return -22;
    }
    unsigned long total = super->payload_len;
    if (total == 0) {
        return 0;
    }
    if (total > len) {
        return -34;
    }

    unsigned long offset = 0;
    while (offset < total) {
        unsigned long chunk = total - offset;
        if (chunk > OAFS_SECTOR_SIZE) {
            chunk = OAFS_SECTOR_SIZE;
        }
        unsigned long lba = OAFS_DATA_LBA + offset / OAFS_SECTOR_SIZE;
        if (block_read(g_dev, lba, 1, g_sector) != 0) {
            return -5;
        }
        memcpy((unsigned char *)buf + offset, g_sector, chunk);
        offset += chunk;
    }
    return (long)total;
}

int oafs_save(const void *buf, unsigned long len) {
    if (!g_ready || !buf) {
        return -22;
    }
    if (len > g_capacity) {
        return -28;
    }

    unsigned long offset = 0;
    while (offset < len) {
        unsigned long chunk = len - offset;
        if (chunk > OAFS_SECTOR_SIZE) {
            chunk = OAFS_SECTOR_SIZE;
        }
        memset(g_sector, 0, OAFS_SECTOR_SIZE);
        memcpy(g_sector, (const unsigned char *)buf + offset, chunk);
        unsigned long lba = OAFS_DATA_LBA + offset / OAFS_SECTOR_SIZE;
        if (block_write(g_dev, lba, 1, g_sector) != 0) {
            return -5;
        }
        offset += chunk;
    }

    memset(g_sector, 0, OAFS_SECTOR_SIZE);
    oafs_super_t *super = (oafs_super_t *)g_sector;
    memcpy(super->magic, OAFS_MAGIC, 8);
    super->version = OAFS_VERSION;
    super->block_size = OAFS_SECTOR_SIZE;
    super->payload_len = (unsigned int)len;
    super->reserved = 0;
    if (block_write(g_dev, OAFS_SUPER_LBA, 1, g_sector) != 0) {
        return -5;
    }
    return 0;
}

unsigned long oafs_capacity(void) {
    return g_capacity;
}
