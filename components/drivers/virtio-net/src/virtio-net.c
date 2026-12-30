/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * QEMU virtio-mmio modern network driver.  It probes the virtio-mmio slot
 * bank for device id 1 (network), negotiates VIRTIO_F_VERSION_1 plus the
 * optional MAC/STATUS features, and drives queue 0 (receiveq1) and queue 1
 * (transmitq1) by polling.  Each raw Ethernet frame is preceded by the
 * mandatory 12-byte virtio_net_hdr; no offload or multiqueue features are
 * negotiated, so every packet fits in one descriptor.
 *
 * The same source builds into a baremetal kernel (identity/MMU phys mapping)
 * and into an EL0 user-mode direct driver (rt_phys/rt_cache_flush).  A host
 * unit test can replace the MMIO/DMA hooks through OA_VIRTIO_NET_TEST.
 */

#include "net_ops.h"

#ifndef VIRTIO_MMIO_BASE
#define VIRTIO_MMIO_BASE 0x0a000000UL
#endif
#define VIRTIO_MMIO_STRIDE 0x200UL
#define VIRTIO_MMIO_SLOTS 32
#define VIRTIO_NET_DEVICE_ID 1U

#define VIRTIO_MMIO_MAGIC_VALUE 0x000U
#define VIRTIO_MMIO_VERSION 0x004U
#define VIRTIO_MMIO_DEVICE_ID 0x008U
#define VIRTIO_MMIO_DEVICE_FEATURES 0x010U
#define VIRTIO_MMIO_DEVICE_FEATURES_SEL 0x014U
#define VIRTIO_MMIO_DRIVER_FEATURES 0x020U
#define VIRTIO_MMIO_DRIVER_FEATURES_SEL 0x024U
#define VIRTIO_MMIO_QUEUE_SEL 0x030U
#define VIRTIO_MMIO_QUEUE_NUM_MAX 0x034U
#define VIRTIO_MMIO_QUEUE_NUM 0x038U
#define VIRTIO_MMIO_QUEUE_READY 0x044U
#define VIRTIO_MMIO_QUEUE_NOTIFY 0x050U
#define VIRTIO_MMIO_STATUS 0x070U
#define VIRTIO_MMIO_QUEUE_DESC_LOW 0x080U
#define VIRTIO_MMIO_QUEUE_DESC_HIGH 0x084U
#define VIRTIO_MMIO_QUEUE_DRIVER_LOW 0x090U
#define VIRTIO_MMIO_QUEUE_DRIVER_HIGH 0x094U
#define VIRTIO_MMIO_QUEUE_DEVICE_LOW 0x0a0U
#define VIRTIO_MMIO_QUEUE_DEVICE_HIGH 0x0a4U
#define VIRTIO_MMIO_CONFIG 0x100U

#define VIRTIO_MAGIC 0x74726976U
#define VIRTIO_VERSION_MODERN 2U
#define VIRTIO_STATUS_ACKNOWLEDGE 1U
#define VIRTIO_STATUS_DRIVER 2U
#define VIRTIO_STATUS_DRIVER_OK 4U
#define VIRTIO_STATUS_FEATURES_OK 8U
#define VIRTIO_STATUS_FAILED 128U

#define VIRTIO_NET_F_MAC 5U
#define VIRTIO_NET_F_STATUS 16U
#define VIRTIO_NET_S_LINK_UP 1U
#define VIRTIO_F_VERSION_1 32U

#define VNET_RXQ 0U
#define VNET_TXQ 1U
#define VNET_QUEUE_SIZE 16U
#define VNET_DESC_OFF 0U
#define VNET_AVAIL_OFF 512U
#define VNET_USED_OFF 1024U
#define VNET_DESC_F_WRITE 2U
#define VNET_HDR_SIZE 12U
#define VNET_BUF_STRIDE 4096U
#define VNET_BUF_SIZE (VNET_HDR_SIZE + OA_NET_FRAME_MAX)
#define VNET_ETH_MIN 14U
#define VNET_HANDLES 4

typedef struct {
    unsigned long long addr;
    unsigned int len;
    unsigned short flags;
    unsigned short next;
} __attribute__((packed)) vnet_desc_t;

typedef struct {
    unsigned short flags;
    unsigned short idx;
    unsigned short ring[VNET_QUEUE_SIZE];
} vnet_avail_t;

typedef struct {
    unsigned int id;
    unsigned int len;
} vnet_used_elem_t;

typedef struct {
    unsigned short flags;
    unsigned short idx;
    vnet_used_elem_t ring[VNET_QUEUE_SIZE];
} vnet_used_t;

_Static_assert(sizeof(vnet_desc_t) == 16, "virtio descriptor layout");
_Static_assert(sizeof(vnet_avail_t) == 36, "virtio avail layout");
_Static_assert(sizeof(vnet_used_t) == 132, "virtio used layout");
_Static_assert(VNET_USED_OFF + sizeof(vnet_used_t) <= VNET_BUF_STRIDE,
               "virtqueue must fit in one page");
_Static_assert(VNET_BUF_SIZE <= VNET_BUF_STRIDE,
               "DMA buffer must fit in one page");

#ifdef OA_VIRTIO_NET_TEST
#include <string.h>
unsigned int oa_virtio_net_test_mmio_read32(unsigned long long addr);
void oa_virtio_net_test_mmio_write32(unsigned long long addr,
                                     unsigned int value);
unsigned int oa_virtio_net_test_mmio_read8(unsigned long long addr);
unsigned long long oa_virtio_net_test_phys(const void *ptr);

static unsigned int vnet_mmio_read32(unsigned long long addr) {
    return oa_virtio_net_test_mmio_read32(addr);
}
static void vnet_mmio_write32(unsigned long long addr, unsigned int value) {
    oa_virtio_net_test_mmio_write32(addr, value);
}
static unsigned int vnet_mmio_read8(unsigned long long addr) {
    return oa_virtio_net_test_mmio_read8(addr);
}
static unsigned long long vnet_phys(const void *ptr) {
    return oa_virtio_net_test_phys(ptr);
}
static void vnet_barrier(void) {
    __sync_synchronize();
}
static void vnet_dma_clean(void *ptr, unsigned int len) {
    (void)ptr;
    (void)len;
}
static void vnet_dma_invalidate(void *ptr, unsigned int len) {
    (void)ptr;
    (void)len;
}
#else
void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

#if defined(OA_USER_MODE)
#include "runtime.h"
static void vnet_barrier(void) {
    __asm__ volatile("dsb sy; isb" ::: "memory");
}
static unsigned int vnet_mmio_read32(unsigned long long addr) {
    return *(volatile unsigned int *)(unsigned long)addr;
}
static void vnet_mmio_write32(unsigned long long addr, unsigned int value) {
    *(volatile unsigned int *)(unsigned long)addr = value;
    vnet_barrier();
}
static unsigned int vnet_mmio_read8(unsigned long long addr) {
    return *(volatile unsigned char *)(unsigned long)addr;
}
static unsigned long long vnet_phys(const void *ptr) {
    long pa = rt_phys(ptr);
    return pa > 0 ? (unsigned long long)pa : 0;
}
static void vnet_dma_clean(void *ptr, unsigned int len) {
    (void)rt_cache_flush((unsigned long)ptr, (unsigned long)len);
}
static void vnet_dma_invalidate(void *ptr, unsigned int len) {
    (void)rt_cache_flush((unsigned long)ptr, (unsigned long)len);
}
#else
#include "cpu.h"
unsigned long long rt_phys(void *ptr);
static void vnet_barrier(void) {
    cpu_barrier();
}
static unsigned int vnet_mmio_read32(unsigned long long addr) {
    return *(volatile unsigned int *)(unsigned long)addr;
}
static void vnet_mmio_write32(unsigned long long addr, unsigned int value) {
    *(volatile unsigned int *)(unsigned long)addr = value;
    vnet_barrier();
}
static unsigned int vnet_mmio_read8(unsigned long long addr) {
    return *(volatile unsigned char *)(unsigned long)addr;
}
static unsigned long long vnet_phys(const void *ptr) {
    return rt_phys((void *)ptr);
}
static void vnet_dma_clean(void *ptr, unsigned int len) {
    cpu_cache_clean_range((unsigned long)ptr,
                          (unsigned long)ptr + (unsigned long)len);
}
static void vnet_dma_invalidate(void *ptr, unsigned int len) {
    cpu_cache_invalidate_range((unsigned long)ptr,
                               (unsigned long)ptr + (unsigned long)len);
}
#endif
#endif

typedef struct {
    int ready;
    unsigned long long base;
    unsigned int features_lo;
    unsigned int features_hi;
    unsigned int has_mac;
    unsigned int has_status;
    unsigned int link_up;
    unsigned char mac[6];
    unsigned long long rx_pa[VNET_QUEUE_SIZE];
    unsigned long long tx_pa[VNET_QUEUE_SIZE];
    unsigned short rx_seen;
    unsigned short tx_seen;
    unsigned int tx_next;
    unsigned char tx_busy[VNET_QUEUE_SIZE];
    unsigned int rx_frames;
    unsigned int rx_errors;
    unsigned int tx_frames;
    unsigned int tx_errors;
    unsigned int tx_busy_count;
} vnet_dev_t;

static vnet_dev_t g_vnet;
static unsigned char g_rx_queue[VNET_BUF_STRIDE] __attribute__((aligned(4096)));
static unsigned char g_tx_queue[VNET_BUF_STRIDE] __attribute__((aligned(4096)));
static unsigned char g_rx_buf[VNET_QUEUE_SIZE][VNET_BUF_STRIDE]
    __attribute__((aligned(4096)));
static unsigned char g_tx_buf[VNET_QUEUE_SIZE][VNET_BUF_STRIDE]
    __attribute__((aligned(4096)));

static vnet_desc_t *vnet_desc(unsigned char *queue) {
    return (vnet_desc_t *)(queue + VNET_DESC_OFF);
}

static volatile vnet_avail_t *vnet_avail(unsigned char *queue) {
    return (volatile vnet_avail_t *)(queue + VNET_AVAIL_OFF);
}

static volatile vnet_used_t *vnet_used(unsigned char *queue) {
    return (volatile vnet_used_t *)(queue + VNET_USED_OFF);
}

static unsigned int vnet_reg_read(unsigned int offset) {
    return vnet_mmio_read32(g_vnet.base + offset);
}

static void vnet_reg_write(unsigned int offset, unsigned int value) {
    vnet_mmio_write32(g_vnet.base + offset, value);
}

static unsigned int vnet_config_read8(unsigned int offset) {
    return vnet_mmio_read8(g_vnet.base + VIRTIO_MMIO_CONFIG + offset);
}

static unsigned int vnet_status_link_up(void) {
    if (!g_vnet.has_status) {
        return 1U;
    }
    unsigned int status = vnet_config_read8(6) |
                          (vnet_config_read8(7) << 8);
    return (status & VIRTIO_NET_S_LINK_UP) ? 1U : 0U;
}

static void vnet_queue_clean(unsigned char *queue) {
    vnet_dma_clean((void *)queue, VNET_USED_OFF);
}

static void vnet_queue_poll_used(unsigned char *queue) {
    vnet_dma_invalidate((void *)(queue + VNET_USED_OFF),
                        (unsigned int)sizeof(vnet_used_t));
    vnet_barrier();
}

static int vnet_queue_setup(unsigned int queue_index,
                            unsigned char *queue) {
    vnet_reg_write(VIRTIO_MMIO_QUEUE_SEL, queue_index);
    if (vnet_reg_read(VIRTIO_MMIO_QUEUE_NUM_MAX) < VNET_QUEUE_SIZE) {
        return -5;
    }
    vnet_reg_write(VIRTIO_MMIO_QUEUE_NUM, VNET_QUEUE_SIZE);
    memset(queue, 0, VNET_BUF_STRIDE);

    unsigned long long desc_pa =
        vnet_phys(queue + VNET_DESC_OFF);
    unsigned long long avail_pa =
        vnet_phys(queue + VNET_AVAIL_OFF);
    unsigned long long used_pa =
        vnet_phys(queue + VNET_USED_OFF);
    if (!desc_pa || !avail_pa || !used_pa) {
        return -12;
    }

    vnet_reg_write(VIRTIO_MMIO_QUEUE_DESC_LOW, (unsigned int)desc_pa);
    vnet_reg_write(VIRTIO_MMIO_QUEUE_DESC_HIGH,
                   (unsigned int)(desc_pa >> 32));
    vnet_reg_write(VIRTIO_MMIO_QUEUE_DRIVER_LOW, (unsigned int)avail_pa);
    vnet_reg_write(VIRTIO_MMIO_QUEUE_DRIVER_HIGH,
                   (unsigned int)(avail_pa >> 32));
    vnet_reg_write(VIRTIO_MMIO_QUEUE_DEVICE_LOW, (unsigned int)used_pa);
    vnet_reg_write(VIRTIO_MMIO_QUEUE_DEVICE_HIGH,
                   (unsigned int)(used_pa >> 32));
    vnet_dma_clean((void *)queue, (unsigned int)sizeof(vnet_used_t));
    vnet_reg_write(VIRTIO_MMIO_QUEUE_READY, 1);
    return 0;
}

static void vnet_rx_post(unsigned int id, unsigned int initial) {
    vnet_desc_t *desc = vnet_desc(g_rx_queue);
    volatile vnet_avail_t *avail = vnet_avail(g_rx_queue);

    desc[id].addr = g_vnet.rx_pa[id];
    desc[id].len = VNET_BUF_SIZE;
    desc[id].flags = VNET_DESC_F_WRITE;
    desc[id].next = 0;

    unsigned short idx = avail->idx;
    avail->ring[idx % VNET_QUEUE_SIZE] = (unsigned short)id;
    vnet_barrier();
    avail->idx = (unsigned short)(idx + 1);
    vnet_barrier();
    vnet_dma_clean((void *)g_rx_queue, VNET_USED_OFF);
    if (!initial) {
        vnet_reg_write(VIRTIO_MMIO_QUEUE_NOTIFY, VNET_RXQ);
    }
}

static int vnet_rx_setup(void) {
    for (unsigned int i = 0; i < VNET_QUEUE_SIZE; i++) {
        g_vnet.rx_pa[i] = vnet_phys(g_rx_buf[i]);
        if (!g_vnet.rx_pa[i]) {
            return -12;
        }
        memset(g_rx_buf[i], 0, VNET_BUF_SIZE);
        vnet_dma_clean(g_rx_buf[i], VNET_BUF_SIZE);
    }
    for (unsigned int i = 0; i < VNET_QUEUE_SIZE; i++) {
        vnet_rx_post(i, 1);
    }
    return 0;
}

static int vnet_tx_setup(void) {
    for (unsigned int i = 0; i < VNET_QUEUE_SIZE; i++) {
        g_vnet.tx_pa[i] = vnet_phys(g_tx_buf[i]);
        if (!g_vnet.tx_pa[i]) {
            return -12;
        }
    }
    return 0;
}

static void vnet_reclaim_tx(void) {
    volatile vnet_used_t *used = vnet_used(g_tx_queue);
    vnet_queue_poll_used(g_tx_queue);
    while (used->idx != g_vnet.tx_seen) {
        unsigned int slot = used->ring[g_vnet.tx_seen % VNET_QUEUE_SIZE].id;
        if (slot < VNET_QUEUE_SIZE) {
            g_vnet.tx_busy[slot] = 0;
        } else {
            g_vnet.tx_errors++;
        }
        g_vnet.tx_seen = (unsigned short)(g_vnet.tx_seen + 1);
        vnet_queue_poll_used(g_tx_queue);
    }
}

static int vnet_probe_slot(unsigned int instance) {
    unsigned int seen = 0;
    for (int slot = VIRTIO_MMIO_SLOTS - 1; slot >= 0; slot--) {
        unsigned long long base =
            (unsigned long long)VIRTIO_MMIO_BASE +
            (unsigned long long)slot * VIRTIO_MMIO_STRIDE;
        if (vnet_mmio_read32(base + VIRTIO_MMIO_MAGIC_VALUE) != VIRTIO_MAGIC) {
            continue;
        }
        if (vnet_mmio_read32(base + VIRTIO_MMIO_VERSION) !=
            VIRTIO_VERSION_MODERN) {
            continue;
        }
        if (vnet_mmio_read32(base + VIRTIO_MMIO_DEVICE_ID) !=
            VIRTIO_NET_DEVICE_ID) {
            continue;
        }
        if (seen == instance) {
            return slot;
        }
        seen++;
    }
    return -1;
}

static unsigned int vnet_read_device_feature(unsigned int sel) {
    vnet_reg_write(VIRTIO_MMIO_DEVICE_FEATURES_SEL, sel);
    return vnet_reg_read(VIRTIO_MMIO_DEVICE_FEATURES);
}

static int vnet_negotiate_features(void) {
    unsigned int dev_lo = vnet_read_device_feature(0);
    unsigned int dev_hi = vnet_read_device_feature(1);
    g_vnet.features_lo = dev_lo;
    g_vnet.features_hi = dev_hi;

    if (!(dev_hi & (1U << (VIRTIO_F_VERSION_1 - 32)))) {
        vnet_reg_write(VIRTIO_MMIO_STATUS,
                       VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER |
                           VIRTIO_STATUS_FAILED);
        return -38;
    }

    unsigned int drv_lo = 0;
    if (dev_lo & (1U << VIRTIO_NET_F_MAC)) {
        drv_lo |= 1U << VIRTIO_NET_F_MAC;
    }
    if (dev_lo & (1U << VIRTIO_NET_F_STATUS)) {
        drv_lo |= 1U << VIRTIO_NET_F_STATUS;
    }
    vnet_reg_write(VIRTIO_MMIO_DRIVER_FEATURES_SEL, 0);
    vnet_reg_write(VIRTIO_MMIO_DRIVER_FEATURES, drv_lo);
    vnet_reg_write(VIRTIO_MMIO_DRIVER_FEATURES_SEL, 1);
    vnet_reg_write(VIRTIO_MMIO_DRIVER_FEATURES,
                   1U << (VIRTIO_F_VERSION_1 - 32));
    vnet_barrier();

    g_vnet.has_mac = (drv_lo & (1U << VIRTIO_NET_F_MAC)) ? 1U : 0U;
    g_vnet.has_status =
        (drv_lo & (1U << VIRTIO_NET_F_STATUS)) ? 1U : 0U;
    return 0;
}

static void vnet_read_mac(void) {
    if (g_vnet.has_mac) {
        for (unsigned int i = 0; i < 6; i++) {
            g_vnet.mac[i] = (unsigned char)vnet_config_read8(i);
        }
        return;
    }
    g_vnet.mac[0] = 0x02;
    g_vnet.mac[1] = 0x00;
    g_vnet.mac[2] = 0x00;
    g_vnet.mac[3] = 0x00;
    g_vnet.mac[4] = 0x00;
    g_vnet.mac[5] = 0x01;
}

static int vnet_init_instance(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_vnet.ready) {
        return 0;
    }
    memset(&g_vnet, 0, sizeof(g_vnet));

    int slot = vnet_probe_slot(0);
    if (slot < 0) {
        return -2;
    }
    g_vnet.base = (unsigned long long)VIRTIO_MMIO_BASE +
                  (unsigned long long)slot * VIRTIO_MMIO_STRIDE;

    vnet_reg_write(VIRTIO_MMIO_STATUS, 0);
    vnet_barrier();
    unsigned int status = VIRTIO_STATUS_ACKNOWLEDGE;
    vnet_reg_write(VIRTIO_MMIO_STATUS, status);
    vnet_barrier();
    status |= VIRTIO_STATUS_DRIVER;
    vnet_reg_write(VIRTIO_MMIO_STATUS, status);
    vnet_barrier();

    if (vnet_negotiate_features() != 0) {
        return -38;
    }
    status |= VIRTIO_STATUS_FEATURES_OK;
    vnet_reg_write(VIRTIO_MMIO_STATUS, status);
    vnet_barrier();
    if (!(vnet_reg_read(VIRTIO_MMIO_STATUS) & VIRTIO_STATUS_FEATURES_OK)) {
        vnet_reg_write(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -5;
    }

    if (vnet_queue_setup(VNET_RXQ, g_rx_queue) != 0 ||
        vnet_queue_setup(VNET_TXQ, g_tx_queue) != 0) {
        vnet_reg_write(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -5;
    }
    if (vnet_rx_setup() != 0 || vnet_tx_setup() != 0) {
        vnet_reg_write(VIRTIO_MMIO_STATUS, status | VIRTIO_STATUS_FAILED);
        return -12;
    }

    status |= VIRTIO_STATUS_DRIVER_OK;
    vnet_reg_write(VIRTIO_MMIO_STATUS, status);
    vnet_barrier();

    vnet_read_mac();
    g_vnet.link_up = vnet_status_link_up();
    g_vnet.ready = 1;
    vnet_reg_write(VIRTIO_MMIO_QUEUE_NOTIFY, VNET_RXQ);
    return 0;
}

static int vnet_mac_instance(int instance, unsigned char *buf) {
    if (instance != 0 || !g_vnet.ready || !buf) {
        return -22;
    }
    memcpy(buf, g_vnet.mac, 6);
    return 0;
}

static int vnet_link_instance(int instance, unsigned int *speed_mbps,
                              unsigned int *duplex) {
    if (instance != 0 || !g_vnet.ready) {
        return -22;
    }
    g_vnet.link_up = vnet_status_link_up();
    if (speed_mbps) {
        *speed_mbps = 0;
    }
    if (duplex) {
        *duplex = 0;
    }
    return g_vnet.link_up ? 1 : 0;
}

static int vnet_read_instance(int instance, unsigned char *buf,
                              unsigned int len) {
    if (instance != 0 || !g_vnet.ready || !buf || len == 0) {
        return -22;
    }
    volatile vnet_used_t *used = vnet_used(g_rx_queue);
    for (;;) {
        vnet_queue_poll_used(g_rx_queue);
        if (used->idx == g_vnet.rx_seen) {
            return 0;
        }
        vnet_used_elem_t elem =
            used->ring[g_vnet.rx_seen % VNET_QUEUE_SIZE];
        g_vnet.rx_seen = (unsigned short)(g_vnet.rx_seen + 1);

        unsigned int id = elem.id;
        unsigned int used_len = elem.len;
        if (id >= VNET_QUEUE_SIZE || used_len <= VNET_HDR_SIZE) {
            g_vnet.rx_errors++;
            if (id < VNET_QUEUE_SIZE) {
                vnet_rx_post(id, 0);
            }
            continue;
        }
        unsigned int frame_len = used_len - VNET_HDR_SIZE;
        if (frame_len > OA_NET_FRAME_MAX) {
            frame_len = OA_NET_FRAME_MAX;
        }
        vnet_dma_invalidate(g_rx_buf[id], VNET_HDR_SIZE + frame_len);
        vnet_barrier();
        unsigned int num_buffers =
            (unsigned int)g_rx_buf[id][10] |
            ((unsigned int)g_rx_buf[id][11] << 8);
        if (num_buffers != 1) {
            g_vnet.rx_errors++;
            vnet_rx_post(id, 0);
            continue;
        }
        unsigned int copy_len = frame_len < len ? frame_len : len;
        memcpy(buf, g_rx_buf[id] + VNET_HDR_SIZE, copy_len);
        g_vnet.rx_frames++;
        vnet_rx_post(id, 0);
        return (int)copy_len;
    }
}

static int vnet_write_instance(int instance, const unsigned char *buf,
                               unsigned int len) {
    if (instance != 0 || !g_vnet.ready || !buf) {
        return -22;
    }
    if (len < VNET_ETH_MIN || len > OA_NET_FRAME_MAX) {
        return -22;
    }
    g_vnet.link_up = vnet_status_link_up();
    if (!g_vnet.link_up) {
        return 0;
    }

    vnet_reclaim_tx();
    unsigned int slot = g_vnet.tx_next;
    if (g_vnet.tx_busy[slot]) {
        g_vnet.tx_busy_count++;
        return 0;
    }

    unsigned char *dst = g_tx_buf[slot];
    memset(dst, 0, VNET_HDR_SIZE);
    memcpy(dst + VNET_HDR_SIZE, buf, len);
    vnet_dma_clean(dst, VNET_HDR_SIZE + len);

    vnet_desc_t *desc = vnet_desc(g_tx_queue);
    desc[slot].addr = g_vnet.tx_pa[slot];
    desc[slot].len = VNET_HDR_SIZE + len;
    desc[slot].flags = 0;
    desc[slot].next = 0;

    volatile vnet_avail_t *avail = vnet_avail(g_tx_queue);
    unsigned short idx = avail->idx;
    avail->ring[idx % VNET_QUEUE_SIZE] = (unsigned short)slot;
    vnet_barrier();
    avail->idx = (unsigned short)(idx + 1);
    vnet_barrier();
    vnet_queue_clean(g_tx_queue);
    vnet_reg_write(VIRTIO_MMIO_QUEUE_NOTIFY, VNET_TXQ);

    g_vnet.tx_busy[slot] = 1;
    g_vnet.tx_next = (slot + 1U) % VNET_QUEUE_SIZE;
    g_vnet.tx_frames++;
    return (int)len;
}

static int vnet_info_instance(int instance, unsigned int *info,
                              unsigned int count) {
    if (instance != 0 || !g_vnet.ready || (!info && count != 0)) {
        return -22;
    }
    unsigned int values[12];
    values[0] = VIRTIO_NET_DEVICE_ID;
    values[1] = (unsigned int)g_vnet.base;
    values[2] = g_vnet.features_lo;
    values[3] = g_vnet.features_hi;
    values[4] = 0xffffffffU;
    values[5] = 0;
    values[6] = 0;
    values[7] = g_vnet.link_up;
    values[8] = VNET_QUEUE_SIZE;
    values[9] = g_vnet.link_up;
    values[10] = 0;
    values[11] = 0;
    unsigned int n = count < 12U ? count : 12U;
    for (unsigned int i = 0; i < n; i++) {
        info[i] = values[i];
    }
    return (int)n;
}

static int vnet_stats_instance(int instance, unsigned int *stats,
                               unsigned int count) {
    if (instance != 0 || !g_vnet.ready || (!stats && count != 0)) {
        return -22;
    }
    unsigned int values[5];
    values[0] = g_vnet.rx_frames;
    values[1] = g_vnet.rx_errors;
    values[2] = g_vnet.tx_frames;
    values[3] = g_vnet.tx_errors;
    values[4] = g_vnet.tx_busy_count;
    unsigned int n = count < 5U ? count : 5U;
    for (unsigned int i = 0; i < n; i++) {
        stats[i] = values[i];
    }
    return (int)n;
}

const oa_net_ops_t virtio_net_ops = {
    .init = vnet_init_instance,
    .mac = vnet_mac_instance,
    .link = vnet_link_instance,
    .read = vnet_read_instance,
    .write = vnet_write_instance,
    .info = vnet_info_instance,
    .stats = vnet_stats_instance,
};

#if !defined(OA_USER_MODE)
static int g_net_handle_used[VNET_HANDLES];

static int net_handle_valid(int dev) {
    return dev >= 0 && dev < VNET_HANDLES && g_net_handle_used[dev];
}

int net_open(const char *name) {
    (void)name;
    if (virtio_net_ops.init(0) != 0) {
        return -2;
    }
    for (int i = 0; i < VNET_HANDLES; i++) {
        if (!g_net_handle_used[i]) {
            g_net_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

int net_close(int dev) {
    if (!net_handle_valid(dev)) {
        return -22;
    }
    g_net_handle_used[dev] = 0;
    return 0;
}

int net_mac(int dev, unsigned char *buf) {
    return net_handle_valid(dev) ? virtio_net_ops.mac(0, buf) : -22;
}

int net_link(int dev, unsigned int *speed_mbps, unsigned int *duplex) {
    return net_handle_valid(dev)
               ? virtio_net_ops.link(0, speed_mbps, duplex)
               : -22;
}

int net_read(int dev, unsigned char *buf, unsigned int len) {
    return net_handle_valid(dev) ? virtio_net_ops.read(0, buf, len) : -22;
}

int net_write(int dev, const unsigned char *buf, unsigned int len) {
    return net_handle_valid(dev) ? virtio_net_ops.write(0, buf, len) : -22;
}

int net_info(int dev, unsigned int *info, unsigned int count) {
    return net_handle_valid(dev)
               ? virtio_net_ops.info(0, info, count)
               : -22;
}

int net_stats(int dev, unsigned int *stats, unsigned int count) {
    return net_handle_valid(dev)
               ? virtio_net_ops.stats(0, stats, count)
               : -22;
}
#endif
