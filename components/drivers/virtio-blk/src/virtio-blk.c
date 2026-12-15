/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * QEMU virtio-mmio block driver.  Multiple instances are selected by scanning
 * the virtio-mmio window in ordinal order; each instance owns its queue and
 * I/O pages.  The public block.v1 wrappers are only compiled for kernel
 * builds (OA_BLOCK_LEGACY_API); user-space bindings use the ops table.
 */

#include "block.h"
#include "block_driver.h"

#ifndef VIRTIO_MMIO_BASE
#define VIRTIO_MMIO_BASE 0x0a000000UL
#endif
#define VIRTIO_MMIO_STRIDE 0x200UL
#define VIRTIO_MMIO_SLOTS 32
#define VIRTIO_BLK_MAX_INSTANCES 4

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

typedef struct {
    volatile unsigned char *base;
    virtq_desc_t *desc;
    volatile virtq_avail_t *avail;
    volatile virtq_used_t *used;
    unsigned short used_seen;
    unsigned long long capacity;
    int initialized;
    unsigned char queue_page[4096] __attribute__((aligned(4096)));
    unsigned char io_page[4096] __attribute__((aligned(4096)));
    unsigned long long queue_pa;
    unsigned long long io_pa;
} virtio_blk_dev_t;

static virtio_blk_dev_t g_devs[VIRTIO_BLK_MAX_INSTANCES];

#define DEV_REQ(d) ((virtio_blk_req_t *)((d)->io_page))
#define DEV_DATA(d) ((d)->io_page + 64)
#define DEV_STATUS(d) ((d)->io_page + 576)

unsigned long long mk_phys(void *ptr);

static void virtio_barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static unsigned int mmio_read32(virtio_blk_dev_t *d, unsigned long offset) {
    return *(volatile unsigned int *)(d->base + offset);
}

static void mmio_write32(virtio_blk_dev_t *d, unsigned long offset,
                         unsigned int value) {
    *(volatile unsigned int *)(d->base + offset) = value;
}

static int find_device(virtio_blk_dev_t *d, int instance) {
    int seen = 0;
    /* QEMU virt allocates virtio-mmio transports from the high end of the
     * window downwards; scan high-to-low so instance order matches the
     * profile/run.disks order. */
    for (int i = VIRTIO_MMIO_SLOTS - 1; i >= 0; i--) {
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
        if (seen == instance) {
            d->base = (volatile unsigned char *)base;
            return 0;
        }
        seen++;
    }
    return -2;
}

static int queue_setup(virtio_blk_dev_t *d) {
    mmio_write32(d, VIRTIO_MMIO_QUEUE_SEL, 0);
    if (mmio_read32(d, VIRTIO_MMIO_QUEUE_NUM_MAX) < VIRTQ_SIZE) {
        return -5;
    }
    mmio_write32(d, VIRTIO_MMIO_QUEUE_NUM, VIRTQ_SIZE);

    memset(d->queue_page, 0, sizeof(d->queue_page));
    memset(d->io_page, 0, sizeof(d->io_page));
    d->queue_pa = (unsigned long long)mk_phys(d->queue_page);
    d->io_pa = (unsigned long long)mk_phys(d->io_page);
    if (!d->queue_pa || !d->io_pa) {
        return -12;
    }
    d->desc = (virtq_desc_t *)(d->queue_page + VIRTQ_DESC_OFF);
    d->avail = (volatile virtq_avail_t *)(d->queue_page + VIRTQ_AVAIL_OFF);
    d->used = (volatile virtq_used_t *)(d->queue_page + VIRTQ_USED_OFF);

    mmio_write32(d, VIRTIO_MMIO_QUEUE_DESC_LOW, (unsigned int)d->queue_pa);
    mmio_write32(d, VIRTIO_MMIO_QUEUE_DESC_HIGH,
                 (unsigned int)(d->queue_pa >> 32));
    mmio_write32(d, VIRTIO_MMIO_QUEUE_DRIVER_LOW,
                 (unsigned int)(d->queue_pa + VIRTQ_AVAIL_OFF));
    mmio_write32(d, VIRTIO_MMIO_QUEUE_DRIVER_HIGH,
                 (unsigned int)((d->queue_pa + VIRTQ_AVAIL_OFF) >> 32));
    mmio_write32(d, VIRTIO_MMIO_QUEUE_DEVICE_LOW,
                 (unsigned int)(d->queue_pa + VIRTQ_USED_OFF));
    mmio_write32(d, VIRTIO_MMIO_QUEUE_DEVICE_HIGH,
                 (unsigned int)((d->queue_pa + VIRTQ_USED_OFF) >> 32));
    mmio_write32(d, VIRTIO_MMIO_QUEUE_READY, 1);
    return 0;
}

static int virtio_blk_init_instance(int instance) {
    if (instance < 0 || instance >= VIRTIO_BLK_MAX_INSTANCES) {
        return -22;
    }
    virtio_blk_dev_t *d = &g_devs[instance];
    if (d->initialized) {
        return 0;
    }
    if (find_device(d, instance) != 0) {
        return -2;
    }

    mmio_write32(d, VIRTIO_MMIO_STATUS, 0);
    virtio_barrier();

    unsigned int status = VIRTIO_STATUS_ACKNOWLEDGE;
    mmio_write32(d, VIRTIO_MMIO_STATUS, status);
    virtio_barrier();
    status |= VIRTIO_STATUS_DRIVER;
    mmio_write32(d, VIRTIO_MMIO_STATUS, status);
    virtio_barrier();

    mmio_write32(d, VIRTIO_MMIO_DEVICE_FEATURES_SEL, 1);
    unsigned int features_hi = mmio_read32(d, VIRTIO_MMIO_DEVICE_FEATURES);
    if (!(features_hi & (1U << (VIRTIO_F_VERSION_1 - 32)))) {
        mmio_write32(d, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -38;
    }
    mmio_write32(d, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
    mmio_write32(d, VIRTIO_MMIO_DRIVER_FEATURES, 0);
    mmio_write32(d, VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
    mmio_write32(d, VIRTIO_MMIO_DRIVER_FEATURES,
                 1U << (VIRTIO_F_VERSION_1 - 32));
    virtio_barrier();

    status |= VIRTIO_STATUS_FEATURES_OK;
    mmio_write32(d, VIRTIO_MMIO_STATUS, status);
    virtio_barrier();
    if (!(mmio_read32(d, VIRTIO_MMIO_STATUS) & VIRTIO_STATUS_FEATURES_OK)) {
        mmio_write32(d, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -5;
    }

    if (queue_setup(d) != 0) {
        mmio_write32(d, VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -5;
    }
    virtio_barrier();
    status |= VIRTIO_STATUS_DRIVER_OK;
    mmio_write32(d, VIRTIO_MMIO_STATUS, status);
    virtio_barrier();

    d->capacity = (unsigned long long)mmio_read32(d, VIRTIO_MMIO_CONFIG) |
                  ((unsigned long long)mmio_read32(d, VIRTIO_MMIO_CONFIG + 4)
                   << 32);
    d->used_seen = 0;
    d->initialized = 1;
    return 0;
}

static unsigned long long virtio_blk_capacity_instance(int instance) {
    if (instance < 0 || instance >= VIRTIO_BLK_MAX_INSTANCES) {
        return 0;
    }
    return g_devs[instance].capacity;
}

static int virtio_blk_request(virtio_blk_dev_t *d, unsigned int type,
                              unsigned long long lba, int with_data) {
    if (!d->initialized) {
        return -6;
    }
    DEV_REQ(d)->type = type;
    DEV_REQ(d)->reserved = 0;
    DEV_REQ(d)->sector = lba;
    *DEV_STATUS(d) = 0xff;

    d->desc[0].addr = d->io_pa;
    d->desc[0].len = sizeof(virtio_blk_req_t);
    d->desc[0].flags = VIRTQ_DESC_F_NEXT;
    d->desc[0].next = 1;

    if (with_data) {
        d->desc[1].addr = d->io_pa + 64;
        d->desc[1].len = 512;
        d->desc[1].flags = VIRTQ_DESC_F_NEXT |
                           (type == VIRTIO_BLK_T_IN ? VIRTQ_DESC_F_WRITE : 0);
        d->desc[1].next = 2;
        d->desc[2].addr = d->io_pa + 576;
        d->desc[2].len = 1;
        d->desc[2].flags = VIRTQ_DESC_F_WRITE;
        d->desc[2].next = 0;
    } else {
        d->desc[1].addr = d->io_pa + 576;
        d->desc[1].len = 1;
        d->desc[1].flags = VIRTQ_DESC_F_WRITE;
        d->desc[1].next = 0;
    }

    unsigned short ring = d->avail->idx % VIRTQ_SIZE;
    d->avail->ring[ring] = 0;
    virtio_barrier();
    d->avail->idx++;
    virtio_barrier();
    mmio_write32(d, VIRTIO_MMIO_QUEUE_NOTIFY, 0);
    virtio_barrier();

    while (d->used->idx == d->used_seen) {
        virtio_barrier();
    }
    unsigned short used_index = d->used_seen % VIRTQ_SIZE;
    if (d->used->ring[used_index].id != 0) {
        return -5;
    }
    d->used_seen++;
    virtio_barrier();
    if (*DEV_STATUS(d) != 0) {
        return -5;
    }
    return 0;
}

static int virtio_blk_read_instance(int instance, unsigned long long lba,
                                    unsigned int count, unsigned char *buf) {
    if (instance < 0 || instance >= VIRTIO_BLK_MAX_INSTANCES) {
        return -22;
    }
    virtio_blk_dev_t *d = &g_devs[instance];
    if (!d->initialized || !buf || count == 0) {
        return d->initialized ? -22 : -6;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (lba + i >= d->capacity) {
            return -22;
        }
        int rc = virtio_blk_request(d, VIRTIO_BLK_T_IN, lba + i, 1);
        if (rc != 0) {
            return rc;
        }
        memcpy(buf + (unsigned long)i * 512UL, DEV_DATA(d), 512);
    }
    return 0;
}

static int virtio_blk_write_instance(int instance, unsigned long long lba,
                                     unsigned int count,
                                     const unsigned char *buf) {
    if (instance < 0 || instance >= VIRTIO_BLK_MAX_INSTANCES) {
        return -22;
    }
    virtio_blk_dev_t *d = &g_devs[instance];
    if (!d->initialized || !buf || count == 0) {
        return d->initialized ? -22 : -6;
    }
    for (unsigned int i = 0; i < count; i++) {
        if (lba + i >= d->capacity) {
            return -22;
        }
        memcpy(DEV_DATA(d), buf + (unsigned long)i * 512UL, 512);
        int rc = virtio_blk_request(d, VIRTIO_BLK_T_OUT, lba + i, 1);
        if (rc != 0) {
            return rc;
        }
    }
    return 0;
}

static int virtio_blk_flush_instance(int instance) {
    if (instance < 0 || instance >= VIRTIO_BLK_MAX_INSTANCES) {
        return -22;
    }
    return g_devs[instance].initialized ? 0 : -6;
}

const block_driver_ops_t virtio_blk_driver_ops = {
    .init = virtio_blk_init_instance,
    .capacity = virtio_blk_capacity_instance,
    .read = virtio_blk_read_instance,
    .write = virtio_blk_write_instance,
    .flush = virtio_blk_flush_instance,
};

#ifdef OA_BLOCK_LEGACY_API
struct block_dev {
    int instance;
};

static struct block_dev g_legacy_dev = {0};

block_dev_t *block_open(const char *name) {
    (void)name;
    if (virtio_blk_init_instance(0) != 0) {
        return 0;
    }
    return &g_legacy_dev;
}

int block_close(block_dev_t *dev) {
    (void)dev;
    return 0;
}

unsigned long long block_capacity(block_dev_t *dev) {
    if (!dev) {
        return 0;
    }
    return virtio_blk_capacity_instance(dev->instance);
}

int block_read(block_dev_t *dev, unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (!dev) {
        return -22;
    }
    return virtio_blk_read_instance(dev->instance, lba, count, buf);
}

int block_write(block_dev_t *dev, unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    if (!dev) {
        return -22;
    }
    return virtio_blk_write_instance(dev->instance, lba, count, buf);
}

int block_flush(block_dev_t *dev) {
    if (!dev) {
        return -22;
    }
    return virtio_blk_flush_instance(dev->instance);
}
#endif
