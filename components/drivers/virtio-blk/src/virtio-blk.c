/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "block_ops.h"

#ifndef VIRTIO_MMIO_BASE
#define VIRTIO_MMIO_BASE 0x0a000000UL
#endif
#define VIRTIO_MMIO_STRIDE 0x200UL
#define VIRTIO_MMIO_SLOTS 32

#define VIRTIO_MMIO_MAGIC_VALUE 0x000
#define VIRTIO_MMIO_VERSION 0x004
#define VIRTIO_MMIO_DEVICE_ID 0x008
#define VIRTIO_MMIO_DEVICE_FEATURES 0x010
#define VIRTIO_MMIO_DEVICE_FEATURES_SEL 0x014
#define VIRTIO_MMIO_DRIVER_FEATURES 0x020
#define VIRTIO_MMIO_DRIVER_FEATURES_SEL 0x024
#define VIRTIO_MMIO_QUEUE_SEL 0x030
#define VIRTIO_MMIO_QUEUE_NUM_MAX 0x034
#define VIRTIO_MMIO_QUEUE_NUM 0x038
#define VIRTIO_MMIO_QUEUE_READY 0x044
#define VIRTIO_MMIO_QUEUE_NOTIFY 0x050
#define VIRTIO_MMIO_STATUS 0x070
#define VIRTIO_MMIO_QUEUE_DESC_LOW 0x080
#define VIRTIO_MMIO_QUEUE_DESC_HIGH 0x084
#define VIRTIO_MMIO_QUEUE_DRIVER_LOW 0x090
#define VIRTIO_MMIO_QUEUE_DRIVER_HIGH 0x094
#define VIRTIO_MMIO_QUEUE_DEVICE_LOW 0x0a0
#define VIRTIO_MMIO_QUEUE_DEVICE_HIGH 0x0a4
#define VIRTIO_MMIO_CONFIG 0x100

#define VIRTIO_MAGIC 0x74726976U
#define VIRTIO_VERSION_MODERN 2U
#define VIRTIO_DEVICE_BLOCK 2U

#define VIRTIO_STATUS_ACKNOWLEDGE 1U
#define VIRTIO_STATUS_DRIVER 2U
#define VIRTIO_STATUS_DRIVER_OK 4U
#define VIRTIO_STATUS_FEATURES_OK 8U
#define VIRTIO_STATUS_FAILED 128U

#define VIRTIO_F_VERSION_1 32U
#define VIRTQ_SIZE 8
#define VIRTQ_DESC_OFF 0
#define VIRTQ_AVAIL_OFF 128
#define VIRTQ_USED_OFF 148

#define VIRTQ_DESC_F_NEXT 1U
#define VIRTQ_DESC_F_WRITE 2U

#define VIRTIO_BLK_T_IN 0U
#define VIRTIO_BLK_T_OUT 1U

typedef struct {
    unsigned long long addr;
    unsigned int len;
    unsigned short flags;
    unsigned short next;
} virtq_desc_t;

typedef struct {
    unsigned short flags;
    unsigned short idx;
    unsigned short ring[VIRTQ_SIZE];
} virtq_avail_t;

typedef struct {
    unsigned short flags;
    unsigned short idx;
    struct {
        unsigned int id;
        unsigned int len;
    } ring[VIRTQ_SIZE];
} virtq_used_t;

typedef struct {
    unsigned int type;
    unsigned int reserved;
    unsigned long long sector;
} virtio_blk_req_t;

static volatile unsigned char *g_base;
static virtq_desc_t *g_desc;
static volatile virtq_avail_t *g_avail;
static volatile virtq_used_t *g_used;
static unsigned short g_used_seen;
static unsigned long long g_capacity;
static int g_initialized;

static unsigned char g_queue_page[4096] __attribute__((aligned(4096)));
static unsigned char g_io_page[4096] __attribute__((aligned(4096)));
static unsigned long long g_queue_pa;
static unsigned long long g_io_pa;

#define G_REQ ((virtio_blk_req_t *)g_io_page)
#define G_DATA (g_io_page + 64)
#define G_STATUS (g_io_page + 576)

unsigned long long mk_phys(void *ptr);

static void virtio_barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static unsigned int mmio_read32(unsigned long offset) {
    return *(volatile unsigned int *)(g_base + offset);
}

static void mmio_write32(unsigned long offset, unsigned int value) {
    *(volatile unsigned int *)(g_base + offset) = value;
}

static int find_device(void) {
    for (int i = 0; i < VIRTIO_MMIO_SLOTS; i++) {
        unsigned long base = VIRTIO_MMIO_BASE +
                             (unsigned long)i * VIRTIO_MMIO_STRIDE;
        volatile unsigned int *regs = (volatile unsigned int *)base;
        if (regs[VIRTIO_MMIO_MAGIC_VALUE / 4] != VIRTIO_MAGIC) {
            continue;
        }
        if (regs[VIRTIO_MMIO_VERSION / 4] != VIRTIO_VERSION_MODERN) {
            continue;
        }
        if (regs[VIRTIO_MMIO_DEVICE_ID / 4] != VIRTIO_DEVICE_BLOCK) {
            continue;
        }
        g_base = (volatile unsigned char *)base;
        return 0;
    }
    return -2;
}

static int queue_setup(void) {
    mmio_write32(VIRTIO_MMIO_QUEUE_SEL, 0);
    if (mmio_read32(VIRTIO_MMIO_QUEUE_NUM_MAX) < VIRTQ_SIZE) {
        return -5;
    }
    mmio_write32(VIRTIO_MMIO_QUEUE_NUM, VIRTQ_SIZE);

    memset(g_queue_page, 0, sizeof(g_queue_page));
    memset(g_io_page, 0, sizeof(g_io_page));
    g_queue_pa = mk_phys(g_queue_page);
    g_io_pa = mk_phys(g_io_page);
    if (!g_queue_pa || !g_io_pa) {
        return -12;
    }
    g_desc = (virtq_desc_t *)(g_queue_page + VIRTQ_DESC_OFF);
    g_avail = (volatile virtq_avail_t *)(g_queue_page + VIRTQ_AVAIL_OFF);
    g_used = (volatile virtq_used_t *)(g_queue_page + VIRTQ_USED_OFF);

    mmio_write32(VIRTIO_MMIO_QUEUE_DESC_LOW, (unsigned int)g_queue_pa);
    mmio_write32(VIRTIO_MMIO_QUEUE_DESC_HIGH,
                 (unsigned int)(g_queue_pa >> 32));
    mmio_write32(VIRTIO_MMIO_QUEUE_DRIVER_LOW,
                 (unsigned int)(g_queue_pa + VIRTQ_AVAIL_OFF));
    mmio_write32(VIRTIO_MMIO_QUEUE_DRIVER_HIGH,
                 (unsigned int)((g_queue_pa + VIRTQ_AVAIL_OFF) >> 32));
    mmio_write32(VIRTIO_MMIO_QUEUE_DEVICE_LOW,
                 (unsigned int)(g_queue_pa + VIRTQ_USED_OFF));
    mmio_write32(VIRTIO_MMIO_QUEUE_DEVICE_HIGH,
                 (unsigned int)((g_queue_pa + VIRTQ_USED_OFF) >> 32));
    mmio_write32(VIRTIO_MMIO_QUEUE_READY, 1);
    return 0;
}

static int virtio_blk_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_initialized) {
        return 0;
    }
    if (find_device() != 0) {
        return -2;
    }

    mmio_write32(VIRTIO_MMIO_STATUS, 0);
    virtio_barrier();

    unsigned int status = VIRTIO_STATUS_ACKNOWLEDGE;
    mmio_write32(VIRTIO_MMIO_STATUS, status);
    virtio_barrier();
    status |= VIRTIO_STATUS_DRIVER;
    mmio_write32(VIRTIO_MMIO_STATUS, status);
    virtio_barrier();

    mmio_write32(VIRTIO_MMIO_DEVICE_FEATURES_SEL, 1);
    unsigned int features_hi = mmio_read32(VIRTIO_MMIO_DEVICE_FEATURES);
    if (!(features_hi & (1U << (VIRTIO_F_VERSION_1 - 32)))) {
        mmio_write32(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -38;
    }
    mmio_write32(VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
    mmio_write32(VIRTIO_MMIO_DRIVER_FEATURES, 0);
    mmio_write32(VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
    mmio_write32(VIRTIO_MMIO_DRIVER_FEATURES,
                 1U << (VIRTIO_F_VERSION_1 - 32));
    virtio_barrier();

    status |= VIRTIO_STATUS_FEATURES_OK;
    mmio_write32(VIRTIO_MMIO_STATUS, status);
    virtio_barrier();
    if (!(mmio_read32(VIRTIO_MMIO_STATUS) & VIRTIO_STATUS_FEATURES_OK)) {
        mmio_write32(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -5;
    }

    if (queue_setup() != 0) {
        mmio_write32(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -5;
    }
    virtio_barrier();
    status |= VIRTIO_STATUS_DRIVER_OK;
    mmio_write32(VIRTIO_MMIO_STATUS, status);
    virtio_barrier();

    g_capacity = (unsigned long long)mmio_read32(VIRTIO_MMIO_CONFIG) |
                 ((unsigned long long)mmio_read32(VIRTIO_MMIO_CONFIG + 4) << 32);
    g_used_seen = 0;
    g_initialized = 1;
    return 0;
}

static unsigned long long virtio_blk_capacity(int instance) {
    return instance == 0 ? g_capacity : 0;
}

static int block_request(unsigned int type, unsigned long long lba,
                         int with_data) {
    if (!g_initialized) {
        return -6;
    }
    G_REQ->type = type;
    G_REQ->reserved = 0;
    G_REQ->sector = lba;
    *G_STATUS = 0xff;

    g_desc[0].addr = g_io_pa;
    g_desc[0].len = sizeof(virtio_blk_req_t);
    g_desc[0].flags = VIRTQ_DESC_F_NEXT;
    g_desc[0].next = 1;

    if (with_data) {
        g_desc[1].addr = g_io_pa + 64;
        g_desc[1].len = 512;
        g_desc[1].flags = VIRTQ_DESC_F_NEXT |
                          (type == VIRTIO_BLK_T_IN ? VIRTQ_DESC_F_WRITE : 0);
        g_desc[1].next = 2;
        g_desc[2].addr = g_io_pa + 576;
        g_desc[2].len = 1;
        g_desc[2].flags = VIRTQ_DESC_F_WRITE;
        g_desc[2].next = 0;
    } else {
        g_desc[1].addr = g_io_pa + 576;
        g_desc[1].len = 1;
        g_desc[1].flags = VIRTQ_DESC_F_WRITE;
        g_desc[1].next = 0;
    }

    unsigned short ring = g_avail->idx % VIRTQ_SIZE;
    g_avail->ring[ring] = 0;
    virtio_barrier();
    g_avail->idx++;
    virtio_barrier();
    mmio_write32(VIRTIO_MMIO_QUEUE_NOTIFY, 0);
    virtio_barrier();

    while (g_used->idx == g_used_seen) {
        virtio_barrier();
    }
    unsigned short used_index = g_used_seen % VIRTQ_SIZE;
    if (g_used->ring[used_index].id != 0) {
        return -5;
    }
    g_used_seen++;
    virtio_barrier();
    if (*G_STATUS != 0) {
        return -5;
    }
    return 0;
}

static int virtio_blk_read(int instance, unsigned long long lba,
                           unsigned int count, unsigned char *buf) {
    if (instance != 0) {
        return -22;
    }
    if (!buf || count == 0) {
        return -22;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (lba + i >= g_capacity) {
            return -22;
        }
        int rc = block_request(VIRTIO_BLK_T_IN, lba + i, 1);
        if (rc != 0) {
            return rc;
        }
        memcpy(buf + (unsigned long)i * 512UL, G_DATA, 512);
    }
    return 0;
}

static int virtio_blk_write(int instance, unsigned long long lba,
                            unsigned int count, const unsigned char *buf) {
    if (instance != 0) {
        return -22;
    }
    if (!buf || count == 0) {
        return -22;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (lba + i >= g_capacity) {
            return -22;
        }
        memcpy(G_DATA, buf + (unsigned long)i * 512UL, 512);
        int rc = block_request(VIRTIO_BLK_T_OUT, lba + i, 1);
        if (rc != 0) {
            return rc;
        }
    }
    return 0;
}

static int virtio_blk_flush(int instance) {
    return instance == 0 && g_initialized ? 0 : -6;
}

const oa_block_ops_t virtio_blk_ops = {
    .init = virtio_blk_init_instance,
    .capacity = virtio_blk_capacity,
    .read = virtio_blk_read,
    .write = virtio_blk_write,
    .flush = virtio_blk_flush,
};

#define VIRTIO_BLK_HANDLES 4

static int g_handle_used[VIRTIO_BLK_HANDLES];

static int handle_valid(int dev) {
    return dev >= 0 && dev < VIRTIO_BLK_HANDLES && g_handle_used[dev];
}

int block_open(const char *name) {
    (void)name;
    if (virtio_blk_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < VIRTIO_BLK_HANDLES; i++) {
        if (!g_handle_used[i]) {
            g_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

int block_close(int dev) {
    if (!handle_valid(dev)) {
        return -22;
    }
    g_handle_used[dev] = 0;
    return 0;
}

unsigned long long block_capacity(int dev) {
    return handle_valid(dev) ? virtio_blk_ops.capacity(0) : 0;
}

int block_read(int dev, unsigned long long lba,
               unsigned int count, unsigned char *buf) {
    if (!handle_valid(dev)) {
        return -22;
    }
    return virtio_blk_ops.read(0, lba, count, buf);
}

int block_write(int dev, unsigned long long lba,
                unsigned int count, const unsigned char *buf) {
    if (!handle_valid(dev)) {
        return -22;
    }
    return virtio_blk_ops.write(0, lba, count, buf);
}

int block_flush(int dev) {
    if (!handle_valid(dev)) {
        return -22;
    }
    return virtio_blk_ops.flush(0);
}
