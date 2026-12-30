/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Host unit test for the QEMU virtio-snd audio.v1 driver.  A small fake
 * virtio-mmio transport models device feature negotiation, four queues,
 * control commands (PCM_INFO/SET_PARAMS/PREPARE/START/STOP), TX descriptor
 * validation and completion used rings directly in host memory.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "audio_ops.h"

extern const oa_audio_ops_t virtio_snd_ops;

#define MMIO_BASE 0x0a000000ULL
#define MMIO_STRIDE 0x200ULL
#define SLOT_COUNT 32
#define SOUND_SLOT 30
#define LEGACY_SOUND_SLOT 29
#define BLOCK_SLOT 31
#define TEST_QUEUE_SIZE 32U
#define TEST_PERIOD_BYTES 8192U

#define TEST_DMA_BYTES 0x16000U
static uint8_t g_dma[TEST_DMA_BYTES] __attribute__((aligned(4096)));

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

#define VQ_CONTROL 0U
#define VQ_EVENT 1U
#define VQ_TX 2U
#define VQ_RX 3U

#define DESC_F_NEXT 1U
#define DESC_F_WRITE 2U

#define R_PCM_INFO 0x0100U
#define R_PCM_SET_PARAMS 0x0101U
#define R_PCM_PREPARE 0x0102U
#define R_PCM_RELEASE 0x0103U
#define R_PCM_START 0x0104U
#define R_PCM_STOP 0x0105U
#define S_OK 0x8000U
#define S_BAD_MSG 0x8001U

#define FAKE_MAX_PENDING 32

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} fake_desc_t;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[TEST_QUEUE_SIZE];
} fake_avail_t;

typedef struct {
    uint32_t id;
    uint32_t len;
} fake_used_elem_t;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    fake_used_elem_t ring[TEST_QUEUE_SIZE];
} fake_used_t;

typedef struct {
    int present;
    unsigned int version;
    unsigned int device_id;
    unsigned int regs[64];
    unsigned int features_lo;
    unsigned int features_hi;
    unsigned int drv_features[2];
    unsigned int queue_sel;
    unsigned int queue_num[4];
    unsigned int queue_ready[4];
    uint64_t desc[4];
    uint64_t avail[4];
    uint64_t used[4];
    uint32_t used_idx[4];
    uint32_t avail_seen[4];
    int bad_features;
} fake_slot_t;

typedef struct {
    unsigned int head;
    unsigned int len;
    uint8_t *data;
    uint8_t *status;
} fake_pending_tx_t;

typedef struct {
    unsigned int streams;
    unsigned int state;
    unsigned int buffer_bytes;
    unsigned int period_bytes;
    unsigned int features;
    unsigned int channels;
    unsigned int format;
    unsigned int rate;
    unsigned int ctrl_count;
    unsigned int info_count;
    unsigned int set_params_count;
    unsigned int prepare_count;
    unsigned int start_count;
    unsigned int stop_count;
    unsigned int release_count;
    unsigned int bad_msg_count;
    int bad_desc;
    fake_pending_tx_t pending[FAKE_MAX_PENDING];
    unsigned int pending_head;
    unsigned int pending_count;
    int fail_tx_status;
    uint8_t last_pcm[TEST_PERIOD_BYTES];
    unsigned int last_len;
    unsigned int completed_tx;
} fake_sound_t;

static fake_slot_t g_slots[SLOT_COUNT];
static fake_sound_t g_sound;
static long g_now_ms;
static int g_failures;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            g_failures++;                                                      \
        }                                                                      \
    } while (0)

static uint32_t get_le32(const void *data) {
    const uint8_t *p = (const uint8_t *)data;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t get_le16(const void *data) {
    const uint8_t *p = (const uint8_t *)data;
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void put_le16(void *data, uint16_t value) {
    uint8_t *p = (uint8_t *)data;
    p[0] = (uint8_t)(value & 0xffU);
    p[1] = (uint8_t)((value >> 8) & 0xffU);
}

static void put_le32(void *data, uint32_t value) {
    uint8_t *p = (uint8_t *)data;
    p[0] = (uint8_t)(value & 0xffU);
    p[1] = (uint8_t)((value >> 8) & 0xffU);
    p[2] = (uint8_t)((value >> 16) & 0xffU);
    p[3] = (uint8_t)((value >> 24) & 0xffU);
}

static void put_le64(void *data, uint64_t value) {
    put_le32(data, (uint32_t)value);
    put_le32((uint8_t *)data + 4, (uint32_t)(value >> 32));
}

static int in_dma(uint64_t addr, uint64_t len) {
    uint64_t base = (uint64_t)(uintptr_t)&g_dma[0];
    if (addr < base || addr + len < addr) {
        return 0;
    }
    return addr + len <= base + sizeof(g_dma);
}

static int addr_split(uint64_t addr, unsigned int *slot, unsigned int *off) {
    if (addr < MMIO_BASE) {
        return 0;
    }
    uint64_t rel = addr - MMIO_BASE;
    if (rel >= (uint64_t)SLOT_COUNT * MMIO_STRIDE) {
        return 0;
    }
    *slot = (unsigned int)(rel / MMIO_STRIDE);
    *off = (unsigned int)(rel % MMIO_STRIDE);
    return 1;
}

static fake_desc_t *slot_desc(fake_slot_t *s, unsigned int q) {
    return (fake_desc_t *)(uintptr_t)s->desc[q];
}

static fake_avail_t *slot_avail(fake_slot_t *s, unsigned int q) {
    return (fake_avail_t *)(uintptr_t)s->avail[q];
}

static fake_used_t *slot_used(fake_slot_t *s, unsigned int q) {
    return (fake_used_t *)(uintptr_t)s->used[q];
}

static void push_used(fake_slot_t *s, unsigned int q, uint32_t id,
                      uint32_t len) {
    fake_used_t *used = slot_used(s, q);
    unsigned int qn = s->queue_num[q];
    unsigned int idx = s->used_idx[q];
    used->ring[idx % qn].id = id;
    used->ring[idx % qn].len = len;
    s->used_idx[q] = idx + 1U;
    used->idx = (uint16_t)(idx + 1U);
}

static void model_control_cmd(fake_slot_t *s, unsigned int head) {
    fake_desc_t *desc = slot_desc(s, VQ_CONTROL);
    unsigned int qn = s->queue_num[VQ_CONTROL];
    if (head >= qn) {
        g_sound.bad_desc = 1;
        return;
    }
    fake_desc_t *req_d = &desc[head];
    if ((req_d->flags & DESC_F_WRITE) != 0U ||
        !(req_d->flags & DESC_F_NEXT)) {
        g_sound.bad_desc = 1;
        return;
    }
    unsigned int resp_id = req_d->next;
    if (resp_id >= qn || resp_id == head) {
        g_sound.bad_desc = 1;
        return;
    }
    fake_desc_t *resp_d = &desc[resp_id];
    if ((resp_d->flags & DESC_F_WRITE) == 0U || resp_d->len < 4U ||
        !in_dma(req_d->addr, req_d->len) ||
        !in_dma(resp_d->addr, resp_d->len)) {
        g_sound.bad_desc = 1;
        return;
    }
    const uint8_t *req = (const uint8_t *)(uintptr_t)req_d->addr;
    uint8_t *resp = (uint8_t *)(uintptr_t)resp_d->addr;
    uint32_t code = get_le32(req);
    uint32_t response = S_OK;
    uint32_t payload_len = 0;

    g_sound.ctrl_count++;
    switch (code) {
    case R_PCM_INFO: {
        if (req_d->len != 16U || !(resp_d->flags & DESC_F_NEXT)) {
            g_sound.bad_desc = 1;
            return;
        }
        unsigned int info_id = resp_d->next;
        if (info_id >= qn) {
            g_sound.bad_desc = 1;
            return;
        }
        fake_desc_t *info_d = &desc[info_id];
        uint32_t start = get_le32(req + 4);
        uint32_t count = get_le32(req + 8);
        uint32_t size = get_le32(req + 12);
        if ((info_d->flags & DESC_F_WRITE) == 0U || size != 32U ||
            start > g_sound.streams || count > g_sound.streams - start ||
            info_d->len < count * 32U ||
            !in_dma(info_d->addr, info_d->len)) {
            g_sound.bad_desc = 1;
            return;
        }
        uint8_t *info = (uint8_t *)(uintptr_t)info_d->addr;
        memset(info, 0, count * 32U);
        for (uint32_t i = 0; i < count; i++) {
            uint8_t *p = info + i * 32U;
            uint32_t stream = start + i;
            uint32_t out_count = g_sound.streams / 2U +
                                 (g_sound.streams & 1U);
            put_le32(p, 0);
            put_le32(p + 4, 0);
            put_le64(p + 8, 1ULL << 5);   /* S16 */
            put_le64(p + 16, 1ULL << 7);  /* 48000 */
            p[24] = (uint8_t)(stream < out_count ? 0U : 1U);
            p[25] = 1;
            p[26] = 2;
        }
        g_sound.info_count++;
        payload_len = count * 32U;
        break;
    }
    case R_PCM_SET_PARAMS: {
        if (req_d->len != 24U || resp_d->flags & DESC_F_NEXT) {
            g_sound.bad_desc = 1;
            return;
        }
        unsigned int stream = get_le32(req + 4);
        unsigned int buffer_bytes = get_le32(req + 8);
        unsigned int period_bytes = get_le32(req + 12);
        unsigned int features = get_le32(req + 16);
        unsigned int channels = req[20];
        unsigned int format = req[21];
        unsigned int rate = req[22];
        if (stream != 0U ||
            (g_sound.state > 2U && g_sound.state != 5U) ||
            channels != 2U || format != 5U || rate != 7U ||
            features != 0U || period_bytes == 0U ||
            buffer_bytes == 0U || (buffer_bytes % period_bytes) != 0U) {
            response = S_BAD_MSG;
            g_sound.bad_msg_count++;
            break;
        }
        g_sound.buffer_bytes = buffer_bytes;
        g_sound.period_bytes = period_bytes;
        g_sound.features = features;
        g_sound.channels = channels;
        g_sound.format = format;
        g_sound.rate = rate;
        g_sound.state = 1;
        g_sound.set_params_count++;
        break;
    }
    case R_PCM_PREPARE: {
        if (req_d->len != 8U || resp_d->flags & DESC_F_NEXT ||
            get_le32(req + 4) != 0U ||
            !(g_sound.state == 1U || g_sound.state == 2U ||
              g_sound.state == 5U)) {
            response = S_BAD_MSG;
            g_sound.bad_msg_count++;
            break;
        }
        g_sound.state = 2;
        g_sound.prepare_count++;
        break;
    }
    case R_PCM_START: {
        if (req_d->len != 8U || resp_d->flags & DESC_F_NEXT ||
            get_le32(req + 4) != 0U ||
            !(g_sound.state == 2U || g_sound.state == 4U)) {
            response = S_BAD_MSG;
            g_sound.bad_msg_count++;
            break;
        }
        g_sound.state = 3;
        g_sound.start_count++;
        break;
    }
    case R_PCM_STOP: {
        if (req_d->len != 8U || resp_d->flags & DESC_F_NEXT ||
            get_le32(req + 4) != 0U || g_sound.state != 3U) {
            response = S_BAD_MSG;
            g_sound.bad_msg_count++;
            break;
        }
        g_sound.state = 4;
        g_sound.stop_count++;
        break;
    }
    case R_PCM_RELEASE: {
        if (req_d->len != 8U || resp_d->flags & DESC_F_NEXT ||
            get_le32(req + 4) != 0U ||
            !(g_sound.state == 2U || g_sound.state == 4U)) {
            response = S_BAD_MSG;
            g_sound.bad_msg_count++;
            break;
        }
        g_sound.state = 5;
        g_sound.release_count++;
        break;
    }
    default:
        response = S_BAD_MSG;
        g_sound.bad_msg_count++;
        break;
    }

    put_le32(resp, response);
    push_used(s, VQ_CONTROL, head, 4U + payload_len);
}

static void model_tx_xfer(fake_slot_t *s, unsigned int head) {
    fake_desc_t *desc = slot_desc(s, VQ_TX);
    unsigned int qn = s->queue_num[VQ_TX];
    if (head + 2U >= qn) {
        g_sound.bad_desc = 1;
        return;
    }
    fake_desc_t *d0 = &desc[head];
    fake_desc_t *d1 = &desc[head + 1U];
    fake_desc_t *d2 = &desc[head + 2U];
    if ((d0->flags & DESC_F_WRITE) != 0U ||
        !(d0->flags & DESC_F_NEXT) || d0->next != head + 1U ||
        (d1->flags & DESC_F_WRITE) != 0U ||
        !(d1->flags & DESC_F_NEXT) || d1->next != head + 2U ||
        (d2->flags & DESC_F_WRITE) == 0U || d2->next != 0U ||
        d0->len != 4U || d1->len == 0U || d1->len > TEST_PERIOD_BYTES ||
        d2->len != 8U ||
        !in_dma(d0->addr, d0->len) || !in_dma(d1->addr, d1->len) ||
        !in_dma(d2->addr, d2->len)) {
        g_sound.bad_desc = 1;
        return;
    }
    const uint8_t *xfer = (const uint8_t *)(uintptr_t)d0->addr;
    if (get_le32(xfer) != 0U || g_sound.state == 0U) {
        g_sound.bad_desc = 1;
        return;
    }
    if (g_sound.pending_count >= FAKE_MAX_PENDING) {
        g_sound.bad_desc = 1;
        return;
    }
    unsigned int slot = (g_sound.pending_head + g_sound.pending_count) %
                        FAKE_MAX_PENDING;
    fake_pending_tx_t *item = &g_sound.pending[slot];
    item->head = head;
    item->len = d1->len;
    item->data = (uint8_t *)(uintptr_t)d1->addr;
    item->status = (uint8_t *)(uintptr_t)d2->addr;
    g_sound.pending_count++;
}

static void model_notify(unsigned int slot_index, unsigned int q) {
    if ((int)slot_index != SOUND_SLOT) {
        return;
    }
    fake_slot_t *s = &g_slots[slot_index];
    if (q >= 4U || !s->queue_ready[q]) {
        return;
    }
    fake_avail_t *avail = slot_avail(s, q);
    unsigned int qn = s->queue_num[q];
    if (q == VQ_CONTROL) {
        while (s->avail_seen[q] != avail->idx) {
            unsigned int idx = s->avail_seen[q];
            unsigned int head = avail->ring[idx % qn];
            s->avail_seen[q] = idx + 1U;
            model_control_cmd(s, head);
            avail = slot_avail(s, q);
        }
    } else if (q == VQ_TX) {
        while (s->avail_seen[q] != avail->idx) {
            unsigned int idx = s->avail_seen[q];
            unsigned int head = avail->ring[idx % qn];
            s->avail_seen[q] = idx + 1U;
            model_tx_xfer(s, head);
            avail = slot_avail(s, q);
        }
    }
}

static void model_reset_slot_state(fake_slot_t *s) {
    s->queue_sel = 0;
    s->drv_features[0] = 0;
    s->drv_features[1] = 0;
    for (unsigned int q = 0; q < 4U; q++) {
        s->queue_num[q] = 0;
        s->queue_ready[q] = 0;
        s->desc[q] = 0;
        s->avail[q] = 0;
        s->used[q] = 0;
        s->used_idx[q] = 0;
        s->avail_seen[q] = 0;
    }
}

static void model_init_slot(unsigned int slot, unsigned int version,
                            unsigned int device_id) {
    fake_slot_t *s = &g_slots[slot];
    memset(s, 0, sizeof(*s));
    s->present = 1;
    s->version = version;
    s->device_id = device_id;
    s->regs[VIRTIO_MMIO_MAGIC_VALUE / 4] = VIRTIO_MAGIC;
    s->regs[VIRTIO_MMIO_VERSION / 4] = version;
    s->regs[VIRTIO_MMIO_DEVICE_ID / 4] = device_id;
    s->features_lo = 0;
    s->features_hi = 1U; /* VIRTIO_F_VERSION_1 (bit 32) */
}

static void model_reset_world(void) {
    memset(g_slots, 0, sizeof(g_slots));
    memset(&g_sound, 0, sizeof(g_sound));
    memset(g_dma, 0, sizeof(g_dma));
    g_sound.streams = 2;
    g_now_ms = 1000;
}

static void model_complete_tx(unsigned int count) {
    fake_slot_t *s = &g_slots[SOUND_SLOT];
    while (count > 0U && g_sound.pending_count > 0U) {
        fake_pending_tx_t *item =
            &g_sound.pending[g_sound.pending_head];
        if (item->len > sizeof(g_sound.last_pcm)) {
            g_sound.last_len = 0;
        } else {
            memcpy(g_sound.last_pcm, item->data, item->len);
            g_sound.last_len = item->len;
        }
        uint32_t code = g_sound.fail_tx_status ? S_BAD_MSG : S_OK;
        put_le32(item->status, code);
        put_le32(item->status + 4, 0);
        push_used(s, VQ_TX, item->head, 8);
        g_sound.pending_head =
            (g_sound.pending_head + 1U) % FAKE_MAX_PENDING;
        g_sound.pending_count--;
        g_sound.completed_tx++;
        count--;
    }
}

unsigned int oa_virtio_snd_test_mmio_read32(unsigned long long addr) {
    unsigned int slot;
    unsigned int off;
    if (!addr_split(addr, &slot, &off)) {
        return 0xffffffffU;
    }
    fake_slot_t *s = &g_slots[slot];
    if (!s->present) {
        return 0;
    }
    if (off >= VIRTIO_MMIO_CONFIG) {
        if (off == VIRTIO_MMIO_CONFIG + 4U) {
            return g_sound.streams;
        }
        return 0;
    }
    unsigned int word = off / 4U;
    switch (off) {
    case VIRTIO_MMIO_MAGIC_VALUE:
    case VIRTIO_MMIO_VERSION:
    case VIRTIO_MMIO_DEVICE_ID:
    case VIRTIO_MMIO_STATUS:
        return s->regs[word];
    case VIRTIO_MMIO_DEVICE_FEATURES: {
        unsigned int sel = s->regs[VIRTIO_MMIO_DEVICE_FEATURES_SEL / 4U] & 1U;
        return sel ? s->features_hi : s->features_lo;
    }
    case VIRTIO_MMIO_QUEUE_NUM_MAX:
        return 64U;
    case VIRTIO_MMIO_QUEUE_NUM:
        return s->queue_num[s->queue_sel & 3U];
    case VIRTIO_MMIO_QUEUE_READY:
        return s->queue_ready[s->queue_sel & 3U];
    default:
        return word < 64U ? s->regs[word] : 0U;
    }
}

void oa_virtio_snd_test_mmio_write32(unsigned long long addr,
                                     unsigned int value) {
    unsigned int slot;
    unsigned int off;
    if (!addr_split(addr, &slot, &off) || off >= VIRTIO_MMIO_CONFIG) {
        return;
    }
    fake_slot_t *s = &g_slots[slot];
    if (!s->present) {
        return;
    }
    unsigned int word = off / 4U;
    switch (off) {
    case VIRTIO_MMIO_STATUS:
        if (value == 0U) {
            s->regs[word] = 0;
            model_reset_slot_state(s);
            g_sound.state = 0;
            g_sound.buffer_bytes = 0;
            g_sound.period_bytes = 0;
            g_sound.features = 0;
            g_sound.channels = 0;
            g_sound.format = 0;
            g_sound.rate = 0;
            return;
        }
        if ((value & 8U) != 0U && s->bad_features) {
            value &= ~8U;
        }
        s->regs[word] = value;
        return;
    case VIRTIO_MMIO_DEVICE_FEATURES_SEL:
        s->regs[word] = value & 1U;
        return;
    case VIRTIO_MMIO_DRIVER_FEATURES_SEL:
        s->regs[word] = value & 1U;
        return;
    case VIRTIO_MMIO_DRIVER_FEATURES: {
        unsigned int sel = s->regs[VIRTIO_MMIO_DRIVER_FEATURES_SEL / 4U] & 1U;
        s->drv_features[sel] = value;
        unsigned int supported = sel ? s->features_hi : s->features_lo;
        if ((value & ~supported) != 0U) {
            s->bad_features = 1;
        }
        return;
    }
    case VIRTIO_MMIO_QUEUE_SEL:
        s->queue_sel = value & 3U;
        return;
    case VIRTIO_MMIO_QUEUE_NUM: {
        unsigned int q = s->queue_sel & 3U;
        s->queue_num[q] = value;
        return;
    }
    case VIRTIO_MMIO_QUEUE_READY: {
        unsigned int q = s->queue_sel & 3U;
        s->queue_ready[q] = value & 1U;
        return;
    }
    case VIRTIO_MMIO_QUEUE_DESC_LOW:
    case VIRTIO_MMIO_QUEUE_DESC_HIGH: {
        unsigned int q = s->queue_sel & 3U;
        if (off == VIRTIO_MMIO_QUEUE_DESC_LOW) {
            s->desc[q] = (s->desc[q] & 0xffffffff00000000ULL) | value;
        } else {
            s->desc[q] = (s->desc[q] & 0xffffffffULL) |
                         ((uint64_t)value << 32);
        }
        return;
    }
    case VIRTIO_MMIO_QUEUE_DRIVER_LOW:
    case VIRTIO_MMIO_QUEUE_DRIVER_HIGH: {
        unsigned int q = s->queue_sel & 3U;
        if (off == VIRTIO_MMIO_QUEUE_DRIVER_LOW) {
            s->avail[q] = (s->avail[q] & 0xffffffff00000000ULL) | value;
        } else {
            s->avail[q] = (s->avail[q] & 0xffffffffULL) |
                          ((uint64_t)value << 32);
        }
        return;
    }
    case VIRTIO_MMIO_QUEUE_DEVICE_LOW:
    case VIRTIO_MMIO_QUEUE_DEVICE_HIGH: {
        unsigned int q = s->queue_sel & 3U;
        if (off == VIRTIO_MMIO_QUEUE_DEVICE_LOW) {
            s->used[q] = (s->used[q] & 0xffffffff00000000ULL) | value;
        } else {
            s->used[q] = (s->used[q] & 0xffffffffULL) |
                         ((uint64_t)value << 32);
        }
        return;
    }
    case VIRTIO_MMIO_QUEUE_NOTIFY:
        model_notify(slot, value & 3U);
        return;
    default:
        if (word < 64U) {
            s->regs[word] = value;
        }
        return;
    }
}

unsigned long long oa_virtio_snd_test_dma_alloc(unsigned long size,
                                                unsigned long align) {
    if (size == 0 || size > sizeof(g_dma) || align > 4096UL) {
        return 0;
    }
    memset(g_dma, 0, sizeof(g_dma));
    return (unsigned long long)(uintptr_t)&g_dma[0];
}

unsigned long long oa_virtio_snd_test_phys(const void *ptr) {
    return (unsigned long long)(uintptr_t)ptr;
}

void oa_virtio_snd_test_cache_flush(unsigned long va, unsigned long size) {
    (void)va;
    (void)size;
}

long oa_virtio_snd_test_now_ms(void) {
    return g_now_ms;
}

void oa_virtio_snd_test_log(const char *text, unsigned long len) {
    (void)text;
    (void)len;
}

static void fill_period(uint8_t *pcm, int16_t sample) {
    for (unsigned int i = 0; i < TEST_PERIOD_BYTES / 2U; i++) {
        put_le16(pcm + i * 2U, (uint16_t)sample);
    }
}

static void test_probe_failure(void) {
    model_reset_world();
    audio_status_t st;
    memset(&st, 0, sizeof(st));
    CHECK(virtio_snd_ops.init() < 0);
    CHECK(virtio_snd_ops.poll() < 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.failed == 1U);
    CHECK(st.ready == 0U);
    CHECK(virtio_snd_ops.drain() == 3);
    CHECK(virtio_snd_ops.get_status(0) == -22);
}

static void test_init(void) {
    model_reset_world();
    model_init_slot(BLOCK_SLOT, 2, 2);
    model_init_slot(SOUND_SLOT, 2, 25);
    model_init_slot(LEGACY_SOUND_SLOT, 1, 25);

    CHECK(virtio_snd_ops.init() == 0);
    fake_slot_t *s = &g_slots[SOUND_SLOT];
    CHECK(s->bad_features == 0);
    CHECK(s->drv_features[0] == 0U);
    CHECK(s->drv_features[1] == 1U);
    CHECK((s->regs[VIRTIO_MMIO_STATUS / 4U] & 0x0fU) == 0x0fU);
    for (unsigned int q = 0; q < 4U; q++) {
        CHECK(s->queue_ready[q] == 1U);
        CHECK(s->queue_num[q] == TEST_QUEUE_SIZE);
        CHECK((s->desc[q] & 15ULL) == 0);
        CHECK((s->avail[q] & 1ULL) == 0);
        CHECK((s->used[q] & 3ULL) == 0);
        CHECK(in_dma(s->desc[q], 16U * TEST_QUEUE_SIZE));
        CHECK(in_dma(s->avail[q], 4U + 2U * TEST_QUEUE_SIZE));
        CHECK(in_dma(s->used[q], 4U + 8U * TEST_QUEUE_SIZE));
    }
    CHECK(g_slots[BLOCK_SLOT].queue_ready[0] == 0U);
    CHECK(g_slots[LEGACY_SOUND_SLOT].queue_ready[0] == 0U);
    CHECK(g_sound.bad_desc == 0);
    CHECK(g_sound.info_count == 1U);
    CHECK(g_sound.set_params_count == 1U);
    CHECK(g_sound.prepare_count == 1U);
    CHECK(g_sound.start_count == 1U);
    CHECK(g_sound.bad_msg_count == 0U);
    CHECK(g_sound.state == 3U);
    CHECK(g_sound.buffer_bytes == AUDIO_BUFFER_BYTES);
    CHECK(g_sound.period_bytes == AUDIO_PERIOD_BYTES);
    CHECK(g_sound.channels == 2U);
    CHECK(g_sound.format == 5U);
    CHECK(g_sound.rate == 7U);

    CHECK(virtio_snd_ops.poll() == 0);
    audio_status_t st;
    memset(&st, 0, sizeof(st));
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.ready == 1U);
    CHECK(st.failed == 0U);
    CHECK(st.sample_rate == 48000U);
    CHECK(st.channels == 2U);
    CHECK(st.bits == 16U);
    CHECK(st.period_bytes == AUDIO_PERIOD_BYTES);
    CHECK(st.buffer_bytes == AUDIO_BUFFER_BYTES);
    CHECK(st.volume == 50U);
    CHECK(st.submitted == 0U && st.completed == 0U && st.queued == 0U);
}

static void test_write_volume_and_drain(void) {
    uint8_t pcm[TEST_PERIOD_BYTES];
    audio_status_t st;

    CHECK(virtio_snd_ops.set_volume(50) == 0);
    fill_period(pcm, 10000);
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    CHECK(g_sound.pending_count == 1U);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.submitted == 1U && st.completed == 0U && st.queued == 1U);
    CHECK(st.ready == 1U);
    model_complete_tx(1);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.submitted == 1U && st.completed == 1U && st.queued == 0U);
    CHECK(g_sound.last_len == sizeof(pcm));
    CHECK(get_le16(g_sound.last_pcm) == 5000);
    CHECK(get_le16(g_sound.last_pcm + sizeof(pcm) - 2U) == 5000);
    CHECK(virtio_snd_ops.drain() == 2);
    g_now_ms += 100;
    CHECK(virtio_snd_ops.drain() == 1);

    CHECK(virtio_snd_ops.set_volume(100) == 0);
    fill_period(pcm, -12345);
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    model_complete_tx(1);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK((int16_t)get_le16(g_sound.last_pcm) == -12345);

    CHECK(virtio_snd_ops.set_volume(0) == 0);
    fill_period(pcm, 12345);
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    model_complete_tx(1);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(get_le16(g_sound.last_pcm) == 0);
    CHECK(g_sound.last_len == sizeof(pcm));
    g_now_ms += 100;
    CHECK(virtio_snd_ops.drain() == 1);
    CHECK(virtio_snd_ops.set_volume(101) == -1);
    CHECK(virtio_snd_ops.set_volume(100) == 0);

    CHECK(virtio_snd_ops.write(0, 4) == -22);
    CHECK(virtio_snd_ops.write(pcm, 0) == -22);
    CHECK(virtio_snd_ops.write(pcm, 3) == -22);
    CHECK(virtio_snd_ops.write(pcm, AUDIO_PERIOD_BYTES + 4U) == -22);

    /* Fill all 8 period slots, verify backpressure, then reclaim. */
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    unsigned int base_submitted = st.submitted;
    unsigned int base_completed = st.completed;
    unsigned int base_pending = g_sound.pending_count;
    fill_period(pcm, 1000);
    for (unsigned int i = 0; i < 8U; i++) {
        CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    }
    CHECK(g_sound.pending_count == base_pending + 8U);
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == 0);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.submitted == base_submitted + 8U);
    CHECK(st.completed == base_completed);
    CHECK(st.queued == 8U);
    CHECK(virtio_snd_ops.drain() == 2);

    model_complete_tx(3);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.completed == base_completed + 3U);
    CHECK(st.queued == 5U);
    for (unsigned int i = 0; i < 3U; i++) {
        CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    }
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == 0);
    model_complete_tx(g_sound.pending_count);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.submitted == base_submitted + 11U);
    CHECK(st.completed == base_submitted + 11U);
    CHECK(st.queued == 0U);
    g_now_ms += 100;
    CHECK(virtio_snd_ops.drain() == 1);

    /* A short final period is accepted as long as it is frame aligned. */
    uint8_t short_pcm[4] = {0x34, 0x12, 0x78, 0x56};
    CHECK(virtio_snd_ops.write(short_pcm, sizeof(short_pcm)) == 4);
    model_complete_tx(1);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(g_sound.last_len == sizeof(short_pcm));
    CHECK(get_le16(g_sound.last_pcm) == 0x1234);
    CHECK(get_le16(g_sound.last_pcm + 2) == 0x5678);
    g_now_ms += 100;
    CHECK(virtio_snd_ops.drain() == 1);

    CHECK(g_sound.bad_desc == 0);
    CHECK(g_sound.bad_msg_count == 0U);
}

static void test_stop(void) {
    audio_status_t st;
    uint8_t pcm[4] = {0, 0, 0, 0};
    unsigned int stops = g_sound.stop_count;
    unsigned int starts = g_sound.start_count;

    CHECK(virtio_snd_ops.stop() == 0);
    CHECK(g_sound.stop_count == stops + 1U);
    CHECK(g_sound.state == 4U);
    /* Stopping an already stopped stream is a no-op. */
    CHECK(virtio_snd_ops.stop() == 0);
    CHECK(g_sound.stop_count == stops + 1U);
    CHECK(virtio_snd_ops.poll() == 0);
    CHECK(virtio_snd_ops.get_status(&st) == 0);
    CHECK(st.failed == 0U);
    CHECK(st.ready == 1U);

    /* A write after stop lazily restarts the PCM stream. */
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    CHECK(g_sound.start_count == starts + 1U);
    CHECK(g_sound.state == 3U);
    model_complete_tx(1);
    CHECK(virtio_snd_ops.poll() == 0);
    g_now_ms += 100;
    CHECK(virtio_snd_ops.drain() == 1);

    /* A new client calling init after stop also restarts the stream. */
    CHECK(virtio_snd_ops.stop() == 0);
    CHECK(g_sound.stop_count == stops + 2U);
    CHECK(g_sound.state == 4U);
    CHECK(virtio_snd_ops.init() == 0);
    CHECK(g_sound.start_count == starts + 2U);
    CHECK(g_sound.state == 3U);
    CHECK(virtio_snd_ops.stop() == 0);
    CHECK(g_sound.stop_count == stops + 3U);
    CHECK(g_sound.state == 4U);
    CHECK(virtio_snd_ops.init() == 0);
    CHECK(g_sound.start_count == starts + 3U);
    CHECK(g_sound.state == 3U);
    CHECK(virtio_snd_ops.write(pcm, sizeof(pcm)) == (int)sizeof(pcm));
    model_complete_tx(1);
    CHECK(virtio_snd_ops.poll() == 0);
    g_now_ms += 100;
    CHECK(virtio_snd_ops.drain() == 1);
}

int main(void) {
    test_probe_failure();
    test_init();
    test_write_volume_and_drain();
    test_stop();
    if (g_failures) {
        fprintf(stderr, "virtio-snd test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("virtio-snd test: ok\n");
    return 0;
}
