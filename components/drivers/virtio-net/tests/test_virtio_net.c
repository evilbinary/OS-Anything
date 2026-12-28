/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host unit test for the virtio-mmio net driver.  A small fake virtio-mmio
 * transport implements the device side of feature negotiation, queue setup,
 * TX consumption and RX injection directly in host memory.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "net.h"
#include "net_ops.h"

extern const oa_net_ops_t virtio_net_ops;

#define SLOT_COUNT 32
#define MMIO_BASE 0x0a000000ULL
#define MMIO_STRIDE 0x200ULL
#define NET_SLOT 30
#define BLK_SLOT 31
#define LEGACY_SLOT 29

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
#define VIRTIO_NET_F_MAC 5U
#define VIRTIO_NET_F_STATUS 16U
#define VIRTIO_F_VERSION_1_BIT 0U
#define VNET_QUEUE_SIZE 16U
#define VNET_HDR_SIZE 12U

#define TX_CAPTURE_MAX 64
#define TX_CAPTURE_LEN 2048

typedef struct {
    unsigned long long addr;
    unsigned int len;
    unsigned short flags;
    unsigned short next;
} __attribute__((packed)) fake_desc_t;

typedef struct {
    unsigned short flags;
    unsigned short idx;
    unsigned short ring[VNET_QUEUE_SIZE];
} fake_avail_t;

typedef struct {
    unsigned int id;
    unsigned int len;
} fake_used_elem_t;

typedef struct {
    unsigned short flags;
    unsigned short idx;
    fake_used_elem_t ring[VNET_QUEUE_SIZE];
} fake_used_t;

typedef struct {
    unsigned int regs[64];
    unsigned char config[32];
    unsigned int features_lo;
    unsigned int features_hi;
    unsigned int drv_features[2];
    unsigned int queue_sel;
    unsigned int queue_num[2];
    unsigned int queue_ready[2];
    unsigned long long desc[2];
    unsigned long long avail[2];
    unsigned long long used[2];
    unsigned short tx_seen;
    unsigned short rx_consumed;
    int hold_tx;
    int bad_features;
    int bad_tx_desc;
    unsigned int tx_count;
    unsigned int tx_lens[TX_CAPTURE_MAX];
    unsigned char tx_frames[TX_CAPTURE_MAX][TX_CAPTURE_LEN];
} fake_slot_t;

static fake_slot_t g_slots[SLOT_COUNT];
static int g_failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

static int addr_split(unsigned long long addr, unsigned int *slot,
                      unsigned int *off) {
    if (addr < MMIO_BASE) {
        return 0;
    }
    unsigned long long rel = addr - MMIO_BASE;
    if (rel >= (unsigned long long)SLOT_COUNT * MMIO_STRIDE) {
        return 0;
    }
    *slot = (unsigned int)(rel / MMIO_STRIDE);
    *off = (unsigned int)(rel % MMIO_STRIDE);
    return 1;
}

static void model_process_tx(fake_slot_t *s) {
    if (s->hold_tx || !s->queue_ready[1]) {
        return;
    }
    fake_desc_t *desc = (fake_desc_t *)(uintptr_t)s->desc[1];
    fake_avail_t *avail = (fake_avail_t *)(uintptr_t)s->avail[1];
    fake_used_t *used = (fake_used_t *)(uintptr_t)s->used[1];
    if (!desc || !avail || !used) {
        return;
    }
    unsigned int qn = s->queue_num[1];
    while (s->tx_seen != avail->idx) {
        unsigned int id = avail->ring[s->tx_seen % qn];
        if (id >= qn) {
            s->bad_tx_desc = 1;
            return;
        }
        fake_desc_t *d = &desc[id];
        if (d->flags != 0 || d->len <= VNET_HDR_SIZE) {
            s->bad_tx_desc = 1;
            return;
        }
        const unsigned char *raw = (const unsigned char *)(uintptr_t)d->addr;
        if (!raw) {
            s->bad_tx_desc = 1;
            return;
        }
        for (unsigned int i = 0; i < VNET_HDR_SIZE; i++) {
            if (raw[i] != 0) {
                s->bad_tx_desc = 1;
                break;
            }
        }
        unsigned int flen = d->len - VNET_HDR_SIZE;
        if (s->tx_count < TX_CAPTURE_MAX) {
            if (flen > TX_CAPTURE_LEN) {
                flen = TX_CAPTURE_LEN;
            }
            memcpy(s->tx_frames[s->tx_count], raw + VNET_HDR_SIZE, flen);
            s->tx_lens[s->tx_count] = flen;
        }
        s->tx_count++;
        unsigned int used_slot = used->idx % qn;
        used->ring[used_slot].id = id;
        used->ring[used_slot].len = d->len;
        used->idx++;
        s->tx_seen++;
    }
}

static void model_notify(fake_slot_t *s, unsigned int q) {
    if (q == 1) {
        model_process_tx(s);
    }
}

unsigned int oa_virtio_net_test_mmio_read32(unsigned long long addr) {
    unsigned int slot;
    unsigned int off;
    if (!addr_split(addr, &slot, &off)) {
        return 0xffffffffU;
    }
    fake_slot_t *s = &g_slots[slot];
    switch (off) {
    case VIRTIO_MMIO_QUEUE_NUM_MAX:
        return 256U;
    case VIRTIO_MMIO_DEVICE_FEATURES:
        return (s->regs[VIRTIO_MMIO_DEVICE_FEATURES_SEL / 4] & 1U)
                   ? s->features_hi
                   : s->features_lo;
    case VIRTIO_MMIO_QUEUE_NUM:
        return s->queue_num[s->queue_sel & 1U];
    case VIRTIO_MMIO_QUEUE_READY:
        return s->queue_ready[s->queue_sel & 1U];
    default:
        if (off < 0x100U) {
            return s->regs[off / 4];
        }
        return 0;
    }
}

unsigned int oa_virtio_net_test_mmio_read8(unsigned long long addr) {
    unsigned int slot;
    unsigned int off;
    if (!addr_split(addr, &slot, &off)) {
        return 0xffU;
    }
    fake_slot_t *s = &g_slots[slot];
    if (off >= VIRTIO_MMIO_CONFIG &&
        off - VIRTIO_MMIO_CONFIG < sizeof(s->config)) {
        return s->config[off - VIRTIO_MMIO_CONFIG];
    }
    return 0;
}

static void model_reset_queue_state(fake_slot_t *s) {
    s->queue_sel = 0;
    for (int q = 0; q < 2; q++) {
        s->queue_num[q] = 0;
        s->queue_ready[q] = 0;
        s->desc[q] = 0;
        s->avail[q] = 0;
        s->used[q] = 0;
    }
    s->tx_seen = 0;
    s->rx_consumed = 0;
}

void oa_virtio_net_test_mmio_write32(unsigned long long addr,
                                     unsigned int value) {
    unsigned int slot;
    unsigned int off;
    if (!addr_split(addr, &slot, &off) || off >= 0x100U) {
        return;
    }
    fake_slot_t *s = &g_slots[slot];
    unsigned int q = s->queue_sel & 1U;
    switch (off) {
    case VIRTIO_MMIO_STATUS:
        if (value == 0) {
            s->regs[off / 4] = 0;
            model_reset_queue_state(s);
            return;
        }
        s->regs[off / 4] = value;
        return;
    case VIRTIO_MMIO_DRIVER_FEATURES: {
        unsigned int sel = s->regs[VIRTIO_MMIO_DRIVER_FEATURES_SEL / 4] & 1U;
        s->drv_features[sel] = value;
        if (value & ~((sel == 0) ? s->features_lo : s->features_hi)) {
            s->bad_features = 1;
        }
        return;
    }
    case VIRTIO_MMIO_DEVICE_FEATURES_SEL:
        s->regs[off / 4] = value & 1U;
        return;
    case VIRTIO_MMIO_DRIVER_FEATURES_SEL:
        s->regs[off / 4] = value & 1U;
        return;
    case VIRTIO_MMIO_QUEUE_SEL:
        s->queue_sel = value & 1U;
        return;
    case VIRTIO_MMIO_QUEUE_NUM:
        s->queue_num[q] = value;
        return;
    case VIRTIO_MMIO_QUEUE_READY:
        s->queue_ready[q] = value & 1U;
        return;
    case VIRTIO_MMIO_QUEUE_DESC_LOW:
        s->desc[q] = (s->desc[q] & 0xffffffff00000000ULL) | value;
        return;
    case VIRTIO_MMIO_QUEUE_DESC_HIGH:
        s->desc[q] = (s->desc[q] & 0xffffffffULL) |
                     ((unsigned long long)value << 32);
        return;
    case VIRTIO_MMIO_QUEUE_DRIVER_LOW:
        s->avail[q] = (s->avail[q] & 0xffffffff00000000ULL) | value;
        return;
    case VIRTIO_MMIO_QUEUE_DRIVER_HIGH:
        s->avail[q] = (s->avail[q] & 0xffffffffULL) |
                      ((unsigned long long)value << 32);
        return;
    case VIRTIO_MMIO_QUEUE_DEVICE_LOW:
        s->used[q] = (s->used[q] & 0xffffffff00000000ULL) | value;
        return;
    case VIRTIO_MMIO_QUEUE_DEVICE_HIGH:
        s->used[q] = (s->used[q] & 0xffffffffULL) |
                     ((unsigned long long)value << 32);
        return;
    case VIRTIO_MMIO_QUEUE_NOTIFY:
        model_notify(s, value);
        return;
    default:
        s->regs[off / 4] = value;
        return;
    }
}

unsigned long long oa_virtio_net_test_phys(const void *ptr) {
    return (unsigned long long)(uintptr_t)ptr;
}

static void model_init_device(fake_slot_t *s, unsigned int device_id,
                              unsigned int version) {
    memset(s, 0, sizeof(*s));
    s->regs[VIRTIO_MMIO_MAGIC_VALUE / 4] = VIRTIO_MAGIC;
    s->regs[VIRTIO_MMIO_VERSION / 4] = version;
    s->regs[VIRTIO_MMIO_DEVICE_ID / 4] = device_id;
    s->features_lo = (1U << VIRTIO_NET_F_MAC) |
                     (1U << VIRTIO_NET_F_STATUS) |
                     (1U << 3) | (1U << 15);
    s->features_hi = 1U | (1U << 31);
    s->config[0] = 0x52;
    s->config[1] = 0x54;
    s->config[2] = 0x00;
    s->config[3] = 0x12;
    s->config[4] = 0x34;
    s->config[5] = 0x56;
    s->config[6] = 1;
    s->config[7] = 0;
}

static void model_reset_world(void) {
    memset(g_slots, 0, sizeof(g_slots));
}

static void model_setup_net_fabric(void) {
    model_reset_world();
    model_init_device(&g_slots[NET_SLOT], 1, 2);
    model_init_device(&g_slots[BLK_SLOT], 2, 2);
    model_init_device(&g_slots[LEGACY_SLOT], 1, 1);
}

static int model_push_rx(const unsigned char *frame, unsigned int len) {
    fake_slot_t *s = &g_slots[NET_SLOT];
    if (!s->queue_ready[0] || len + VNET_HDR_SIZE > 4096) {
        return -1;
    }
    fake_desc_t *desc = (fake_desc_t *)(uintptr_t)s->desc[0];
    fake_avail_t *avail = (fake_avail_t *)(uintptr_t)s->avail[0];
    fake_used_t *used = (fake_used_t *)(uintptr_t)s->used[0];
    if (!desc || !avail || !used) {
        return -1;
    }
    unsigned int qn = s->queue_num[0];
    if (s->rx_consumed >= avail->idx) {
        return -1;
    }
    unsigned int id = avail->ring[s->rx_consumed % qn];
    if (id >= qn) {
        return -1;
    }
    fake_desc_t *d = &desc[id];
    if ((d->flags & 2U) == 0 || d->next != 0 ||
        d->len < len + VNET_HDR_SIZE) {
        return -1;
    }
    unsigned char *buf = (unsigned char *)(uintptr_t)d->addr;
    if (!buf) {
        return -1;
    }
    memset(buf, 0, len + VNET_HDR_SIZE);
    buf[10] = 1;
    buf[11] = 0;
    memcpy(buf + VNET_HDR_SIZE, frame, len);
    unsigned int used_slot = used->idx % qn;
    used->ring[used_slot].id = id;
    used->ring[used_slot].len = len + VNET_HDR_SIZE;
    used->idx++;
    s->rx_consumed++;
    return 0;
}

static void fill_frame(unsigned char *frame, unsigned int len,
                       unsigned int seed) {
    for (unsigned int i = 0; i < len; i++) {
        frame[i] = (unsigned char)((i * 7U + seed) & 0xffU);
    }
    for (int i = 0; i < 6; i++) {
        frame[i] = 0xff;
    }
    frame[12] = 0x88;
    frame[13] = 0xb5;
}

static void test_probe_and_init(void) {
    model_reset_world();
    CHECK(virtio_net_ops.init(0) == -2);
    CHECK(net_open(0) == -2);

    model_setup_net_fabric();
    CHECK(virtio_net_ops.init(1) == -22);
    CHECK(virtio_net_ops.init(0) == 0);
    CHECK(virtio_net_ops.init(0) == 0);

    fake_slot_t *s = &g_slots[NET_SLOT];
    CHECK(s->bad_features == 0);
    CHECK(s->drv_features[0] ==
          ((1U << VIRTIO_NET_F_MAC) | (1U << VIRTIO_NET_F_STATUS)));
    CHECK(s->drv_features[1] == (1U << VIRTIO_F_VERSION_1_BIT));
    CHECK((s->regs[VIRTIO_MMIO_STATUS / 4] & 0x0fU) == 0x0fU);
    CHECK(s->queue_ready[0] == 1);
    CHECK(s->queue_ready[1] == 1);
    CHECK(s->queue_num[0] == VNET_QUEUE_SIZE);
    CHECK(s->queue_num[1] == VNET_QUEUE_SIZE);
    CHECK(s->desc[0] != 0 && s->avail[0] != 0 && s->used[0] != 0);
    CHECK(s->desc[1] != 0 && s->avail[1] != 0 && s->used[1] != 0);
    CHECK((s->desc[0] & 15ULL) == 0);
    CHECK((s->used[0] & 3ULL) == 0);
    CHECK((s->avail[0] & 1ULL) == 0);

    fake_avail_t *rx_avail = (fake_avail_t *)(uintptr_t)s->avail[0];
    CHECK(rx_avail->idx == VNET_QUEUE_SIZE);
}

static void test_identity_and_link(void) {
    unsigned char mac[6] = {0};
    unsigned int speed = 99;
    unsigned int duplex = 99;
    unsigned int info[12] = {0};
    fake_slot_t *s = &g_slots[NET_SLOT];

    CHECK(virtio_net_ops.mac(0, mac) == 0);
    CHECK(mac[0] == 0x52 && mac[1] == 0x54 && mac[2] == 0x00 &&
          mac[3] == 0x12 && mac[4] == 0x34 && mac[5] == 0x56);
    CHECK(virtio_net_ops.mac(0, 0) == -22);
    CHECK(virtio_net_ops.link(0, &speed, &duplex) == 1);
    CHECK(speed == 0 && duplex == 0);

    s->config[6] = 0;
    CHECK(virtio_net_ops.link(0, &speed, &duplex) == 0);
    s->config[6] = 1;
    CHECK(virtio_net_ops.link(0, &speed, &duplex) == 1);

    CHECK(virtio_net_ops.info(0, info, 12) == 12);
    CHECK(info[0] == 1);
    CHECK(info[2] == s->features_lo);
    CHECK(info[3] == s->features_hi);
    CHECK(info[8] == VNET_QUEUE_SIZE);
    CHECK(info[9] == 1);
    CHECK(virtio_net_ops.info(0, info, 4) == 4);
    CHECK(virtio_net_ops.info(0, 0, 0) == 0);
    CHECK(virtio_net_ops.info(0, 0, 1) == -22);
}

static void test_tx(void) {
    unsigned char frame[64];
    unsigned int stats[5] = {0};
    fake_slot_t *s = &g_slots[NET_SLOT];
    fill_frame(frame, sizeof(frame), 1);

    unsigned int before = s->tx_count;
    CHECK(virtio_net_ops.write(0, frame, sizeof(frame)) == (int)sizeof(frame));
    CHECK(s->tx_count == before + 1);
    CHECK(s->bad_tx_desc == 0);
    CHECK(s->tx_lens[before] == sizeof(frame));
    CHECK(memcmp(s->tx_frames[before], frame, sizeof(frame)) == 0);

    CHECK(virtio_net_ops.write(0, frame, 13) == -22);
    CHECK(virtio_net_ops.write(0, frame, OA_NET_FRAME_MAX + 1) == -22);
    CHECK(virtio_net_ops.write(0, 0, 60) == -22);

    s->config[6] = 0;
    before = s->tx_count;
    CHECK(virtio_net_ops.write(0, frame, sizeof(frame)) == 0);
    CHECK(s->tx_count == before);
    s->config[6] = 1;

    /* Wrap the ring twice to exercise completion reclaim and descriptor reuse. */
    for (unsigned int i = 0; i < VNET_QUEUE_SIZE * 2 + 2; i++) {
        fill_frame(frame, 60, i + 10);
        CHECK(virtio_net_ops.write(0, frame, 60) == 60);
        CHECK(memcmp(s->tx_frames[(s->tx_count - 1) % TX_CAPTURE_MAX],
                     frame, 60) == 0);
    }
    CHECK(virtio_net_ops.stats(0, stats, 5) == 5);
    CHECK(stats[2] == s->tx_count);
    CHECK(stats[4] == 0);

    /* Hold completions: all 16 slots accept one frame, the 17th is busy. */
    s->hold_tx = 1;
    for (unsigned int i = 0; i < VNET_QUEUE_SIZE; i++) {
        fill_frame(frame, 60, 100 + i);
        CHECK(virtio_net_ops.write(0, frame, 60) == 60);
    }
    fill_frame(frame, 60, 200);
    CHECK(virtio_net_ops.write(0, frame, 60) == 0);
    CHECK(virtio_net_ops.stats(0, stats, 5) == 5);
    CHECK(stats[4] == 1);
    s->hold_tx = 0;
    model_process_tx(s);
    CHECK(virtio_net_ops.write(0, frame, 60) == 60);
}

static void test_rx(void) {
    unsigned char frame[128];
    unsigned char out[OA_NET_FRAME_MAX];
    unsigned int stats[5] = {0};
    fake_slot_t *s = &g_slots[NET_SLOT];
    fill_frame(frame, sizeof(frame), 0x42);

    CHECK(virtio_net_ops.read(0, out, sizeof(out)) == 0);
    CHECK(model_push_rx(frame, sizeof(frame)) == 0);
    CHECK(virtio_net_ops.read(0, out, sizeof(out)) == (int)sizeof(frame));
    CHECK(memcmp(out, frame, sizeof(frame)) == 0);

    fill_frame(frame, 60, 0x77);
    CHECK(model_push_rx(frame, 60) == 0);
    CHECK(virtio_net_ops.read(0, out, 32) == 32);
    CHECK(memcmp(out, frame, 32) == 0);
    CHECK(virtio_net_ops.read(0, out, sizeof(out)) == 0);

    CHECK(virtio_net_ops.stats(0, stats, 5) == 5);
    CHECK(stats[0] == 2);
    CHECK(stats[1] == 0);

    fake_avail_t *avail = (fake_avail_t *)(uintptr_t)s->avail[0];
    CHECK(avail->idx == VNET_QUEUE_SIZE + 2);
    CHECK(virtio_net_ops.read(0, 0, 1) == -22);
    CHECK(virtio_net_ops.read(0, out, 0) == -22);
}

static void test_public_handles(void) {
    unsigned char mac[6] = {0};
    unsigned char frame[60];
    unsigned char out[64];
    fill_frame(frame, sizeof(frame), 0x99);

    int a = net_open(0);
    int b = net_open("net0");
    CHECK(a >= 0);
    CHECK(b >= 0 && b != a);
    CHECK(net_mac(a, mac) == 0);
    CHECK(mac[0] == 0x52 && mac[5] == 0x56);
    CHECK(net_write(a, frame, sizeof(frame)) == (int)sizeof(frame));
    CHECK(model_push_rx(frame, sizeof(frame)) == 0);
    CHECK(net_read(a, out, sizeof(out)) == (int)sizeof(frame));
    CHECK(memcmp(out, frame, sizeof(frame)) == 0);
    CHECK(net_close(a) == 0);
    CHECK(net_close(a) == -22);
    CHECK(net_mac(a, mac) == -22);
    CHECK(net_read(b, out, sizeof(out)) == 0);
    CHECK(net_close(b) == 0);
    CHECK(net_open("net0") >= 0);
}

int main(void) {
    test_probe_and_init();
    test_identity_and_link();
    test_tx();
    test_rx();
    test_public_handles();
    if (g_failures) {
        fprintf(stderr, "virtio-net test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("virtio-net test: ok\n");
    return 0;
}
