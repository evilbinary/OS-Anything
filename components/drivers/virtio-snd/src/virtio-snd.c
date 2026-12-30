/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * QEMU virtio-mmio modern sound device driver (audio.v1 playback).
 *
 * The device exposes four virtqueues (control=0, event=1, tx=2, rx=3).
 * Bring-up resets the device, negotiates VIRTIO_F_VERSION_1, sets up all
 * queues from one physically contiguous non-cacheable DMA arena, queries
 * PCM stream info, configures stream 0/selected output stream for 48 kHz
 * stereo S16_LE, prepares it and starts playback.  audio_write submits one
 * PCM period per TX descriptor chain (xfer header, PCM data, status) and
 * audio_poll reaps completed TX messages from the used ring.  Software
 * volume scaling is applied while copying into the DMA period buffers.
 *
 * The same source builds into an EL0 user-mode direct driver (rt_dma_alloc /
 * rt_phys / rt_console_write_async) and into a host unit test where MMIO and
 * DMA hooks are provided by the test model (OA_VIRTIO_SND_TEST).
 */

#include "audio_ops.h"

#include <stdint.h>

#define OA_AUDIO_WEAK __attribute__((weak))

#ifndef VIRTIO_MMIO_BASE
#define VIRTIO_MMIO_BASE 0x0a000000UL
#endif

#define VSND_MMIO_STRIDE 0x200UL
#define VSND_MMIO_SLOTS 32
#define VSND_DEVICE_ID 25U
#define VSND_VERSION_MODERN 2U
#define VSND_MAGIC 0x74726976U

#define VSND_REG_MAGIC_VALUE 0x000U
#define VSND_REG_VERSION 0x004U
#define VSND_REG_DEVICE_ID 0x008U
#define VSND_REG_DEVICE_FEATURES 0x010U
#define VSND_REG_DEVICE_FEATURES_SEL 0x014U
#define VSND_REG_DRIVER_FEATURES 0x020U
#define VSND_REG_DRIVER_FEATURES_SEL 0x024U
#define VSND_REG_QUEUE_SEL 0x030U
#define VSND_REG_QUEUE_NUM_MAX 0x034U
#define VSND_REG_QUEUE_NUM 0x038U
#define VSND_REG_QUEUE_READY 0x044U
#define VSND_REG_QUEUE_NOTIFY 0x050U
#define VSND_REG_STATUS 0x070U
#define VSND_REG_QUEUE_DESC_LOW 0x080U
#define VSND_REG_QUEUE_DESC_HIGH 0x084U
#define VSND_REG_QUEUE_DRIVER_LOW 0x090U
#define VSND_REG_QUEUE_DRIVER_HIGH 0x094U
#define VSND_REG_QUEUE_DEVICE_LOW 0x0a0U
#define VSND_REG_QUEUE_DEVICE_HIGH 0x0a4U
#define VSND_REG_CONFIG 0x100U

#define VSND_STATUS_ACKNOWLEDGE 1U
#define VSND_STATUS_DRIVER 2U
#define VSND_STATUS_DRIVER_OK 4U
#define VSND_STATUS_FEATURES_OK 8U
#define VSND_STATUS_FAILED 128U
#define VSND_F_VERSION_1_BIT 32U

#define VSND_VQ_CONTROL 0U
#define VSND_VQ_EVENT 1U
#define VSND_VQ_TX 2U
#define VSND_VQ_RX 3U
#define VSND_VQ_MAX 4U
#define VSND_QUEUE_SIZE 32U

#define VSND_DESC_F_NEXT 1U
#define VSND_DESC_F_WRITE 2U

#define VSND_SND_F_CTLS 0U

#define VSND_R_PCM_INFO 0x0100U
#define VSND_R_PCM_SET_PARAMS 0x0101U
#define VSND_R_PCM_PREPARE 0x0102U
#define VSND_R_PCM_RELEASE 0x0103U
#define VSND_R_PCM_START 0x0104U
#define VSND_R_PCM_STOP 0x0105U

#define VSND_S_OK 0x8000U

#define VSND_D_OUTPUT 0U
#define VSND_PCM_FMT_S16 5U
#define VSND_PCM_RATE_48000 7U

#define VSND_PCM_INFO_SIZE 32U
#define VSND_MAX_STREAMS 32U

#define VSND_PCM_PERIOD_BYTES AUDIO_PERIOD_BYTES
#define VSND_PCM_BUFFER_BYTES AUDIO_BUFFER_BYTES
#define VSND_PERIODS (AUDIO_BUFFER_BYTES / AUDIO_PERIOD_BYTES)

/* DMA arena layout: 4 queue pages, control scratch, TX metadata, PCM data. */
#define VSND_ARENA_QUEUE_BASE 0x0000U
#define VSND_ARENA_CTRL_BASE 0x4000U
#define VSND_ARENA_META_BASE 0x5000U
#define VSND_ARENA_PCM_BASE 0x6000U
#define VSND_ARENA_BYTES \
    (VSND_ARENA_PCM_BASE + VSND_PERIODS * VSND_PCM_PERIOD_BYTES)
#define VSND_QUEUE_PAGE_BYTES 4096U
#define VSND_CTRL_REQ_OFF 0U
#define VSND_CTRL_RESP_OFF 128U
#define VSND_CTRL_INFO_OFF 256U
#define VSND_META_XFER_OFF 0U
#define VSND_META_STATUS_OFF 256U
#define VSND_XFER_STRIDE 16U
#define VSND_STATUS_STRIDE 16U

#define VSND_Q_DESC_OFF 0U
#define VSND_Q_AVAIL_OFF 1024U
#define VSND_Q_USED_OFF 2048U

#define VSND_SLOT_FREE 0U
#define VSND_SLOT_INFLIGHT 1U

#define VSND_STAGE_IDLE 0U
#define VSND_STAGE_PROBE 1U
#define VSND_STAGE_READY 2U
#define VSND_STAGE_FAILED 3U

#define VSND_DRAIN_QUIET_MS 50U

typedef struct __attribute__((packed)) {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} vsnd_desc_t;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[VSND_QUEUE_SIZE];
} vsnd_avail_t;

typedef struct {
    uint32_t id;
    uint32_t len;
} vsnd_used_elem_t;

typedef struct __attribute__((packed)) {
    uint16_t flags;
    uint16_t idx;
    vsnd_used_elem_t ring[VSND_QUEUE_SIZE];
} vsnd_used_t;

typedef struct {
    uint8_t *page;
    vsnd_desc_t *desc;
    vsnd_avail_t *avail;
    vsnd_used_t *used;
    uint64_t page_pa;
    uint16_t avail_idx;
    uint16_t used_seen;
} vsnd_vq_t;

typedef struct {
    uint8_t *data;
    uint32_t bytes;
    uint8_t state;
} vsnd_slot_t;

typedef struct {
    uint8_t *arena;
    uint64_t arena_pa;
    uint64_t mmio_base;
    vsnd_vq_t vq[VSND_VQ_MAX];
    vsnd_slot_t slot[VSND_PERIODS];
    uint32_t streams;
    uint32_t stream_id;
    uint32_t stream_features;
    uint32_t write_at;
    uint32_t submitted;
    uint32_t completed;
    uint32_t volume;
    long last_activity_ms;
    uint32_t started;
    uint32_t ready;
    uint32_t running;
    uint32_t accepting;
    uint32_t failed;
    uint32_t stage;
    char stage_name[40];
    char last_error[48];
} vsnd_state_t;

static vsnd_state_t g_vsnd;

#ifdef OA_VIRTIO_SND_TEST
#include <string.h>
unsigned int oa_virtio_snd_test_mmio_read32(unsigned long long addr);
void oa_virtio_snd_test_mmio_write32(unsigned long long addr,
                                     unsigned int value);
unsigned long long oa_virtio_snd_test_dma_alloc(unsigned long size,
                                                unsigned long align);
unsigned long long oa_virtio_snd_test_phys(const void *ptr);
void oa_virtio_snd_test_cache_flush(unsigned long va, unsigned long size);
long oa_virtio_snd_test_now_ms(void);
void oa_virtio_snd_test_log(const char *text, unsigned long len);

static uint32_t vsnd_mmio_read32(uint64_t addr) {
    return oa_virtio_snd_test_mmio_read32(addr);
}
static void vsnd_mmio_write32(uint64_t addr, uint32_t value) {
    oa_virtio_snd_test_mmio_write32(addr, value);
}
static void *vsnd_dma_alloc(unsigned long size, unsigned long align) {
    unsigned long long va = oa_virtio_snd_test_dma_alloc(size, align);
    return va ? (void *)(uintptr_t)va : 0;
}
static uint64_t vsnd_phys(const void *ptr) {
    return oa_virtio_snd_test_phys(ptr);
}
static void vsnd_cache_flush(unsigned long va, unsigned long size) {
    oa_virtio_snd_test_cache_flush(va, size);
}
static long vsnd_now_ms(void) {
    return oa_virtio_snd_test_now_ms();
}
static void vsnd_log(const char *text, unsigned long len) {
    oa_virtio_snd_test_log(text, len);
}
#else
#include "runtime.h"
void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static uint32_t vsnd_mmio_read32(uint64_t addr) {
    return *(volatile uint32_t *)(uintptr_t)addr;
}
static void vsnd_mmio_write32(uint64_t addr, uint32_t value) {
    *(volatile uint32_t *)(uintptr_t)addr = value;
    __asm__ volatile("dsb sy" ::: "memory");
}
static void *vsnd_dma_alloc(unsigned long size, unsigned long align) {
    long va = rt_dma_alloc(size, align);
    return va > 0 ? (void *)(uintptr_t)va : 0;
}
static uint64_t vsnd_phys(const void *ptr) {
    long pa = rt_phys(ptr);
    return pa > 0 ? (uint64_t)pa : 0;
}
static void vsnd_cache_flush(unsigned long va, unsigned long size) {
    (void)rt_cache_flush(va, size);
}
static long vsnd_now_ms(void) {
    return rt_monotonic_ms();
}
static void vsnd_log(const char *text, unsigned long len) {
    (void)rt_console_write_async(text, len);
}
#endif

static void vsnd_barrier(void) {
    __sync_synchronize();
}

static uint32_t vsnd_get32(const void *data) {
    const uint8_t *p = (const uint8_t *)data;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t vsnd_get64(const void *data) {
    const uint8_t *p = (const uint8_t *)data;
    return (uint64_t)vsnd_get32(p) |
           ((uint64_t)vsnd_get32(p + 4) << 32);
}

static void vsnd_put32(void *data, uint32_t value) {
    uint8_t *p = (uint8_t *)data;
    p[0] = (uint8_t)(value & 0xffU);
    p[1] = (uint8_t)((value >> 8) & 0xffU);
    p[2] = (uint8_t)((value >> 16) & 0xffU);
    p[3] = (uint8_t)((value >> 24) & 0xffU);
}

static void vsnd_copy_str(char *dst, const char *src, unsigned long cap) {
    if (!dst || cap == 0) {
        return;
    }
    unsigned long i = 0;
    if (src) {
        while (src[i] && i + 1 < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static uint32_t vsnd_reg_read(uint32_t offset) {
    return vsnd_mmio_read32(g_vsnd.mmio_base + offset);
}

static void vsnd_reg_write(uint32_t offset, uint32_t value) {
    vsnd_mmio_write32(g_vsnd.mmio_base + offset, value);
}

static void *vsnd_arena_at(unsigned int offset) {
    return g_vsnd.arena + offset;
}

static uint64_t vsnd_arena_pa(unsigned int offset) {
    return g_vsnd.arena_pa + offset;
}

static void vsnd_fail(const char *error) {
    g_vsnd.failed = 1;
    g_vsnd.ready = 0;
    g_vsnd.running = 0;
    g_vsnd.accepting = 0;
    g_vsnd.stage = VSND_STAGE_FAILED;
    vsnd_copy_str(g_vsnd.stage_name, "failed",
                  sizeof(g_vsnd.stage_name));
    vsnd_copy_str(g_vsnd.last_error, error ? error : "audio driver failed",
                  sizeof(g_vsnd.last_error));
    static const char msg[] = "[vsnd] init failed\n";
    vsnd_log(msg, sizeof(msg) - 1);
}

static int vsnd_probe(void) {
    for (int slot = VSND_MMIO_SLOTS - 1; slot >= 0; slot--) {
        uint64_t base = (uint64_t)VIRTIO_MMIO_BASE +
                        (uint64_t)slot * VSND_MMIO_STRIDE;
        if (vsnd_mmio_read32(base + VSND_REG_MAGIC_VALUE) != VSND_MAGIC) {
            continue;
        }
        if (vsnd_mmio_read32(base + VSND_REG_VERSION) != VSND_VERSION_MODERN) {
            continue;
        }
        if (vsnd_mmio_read32(base + VSND_REG_DEVICE_ID) != VSND_DEVICE_ID) {
            continue;
        }
        g_vsnd.mmio_base = base;
        return 0;
    }
    return -1;
}

static int vsnd_queue_setup(unsigned int index) {
    vsnd_vq_t *q = &g_vsnd.vq[index];
    unsigned int offset = VSND_ARENA_QUEUE_BASE +
                          index * VSND_QUEUE_PAGE_BYTES;
    uint8_t *page = (uint8_t *)vsnd_arena_at(offset);

    vsnd_reg_write(VSND_REG_QUEUE_SEL, index);
    if (vsnd_reg_read(VSND_REG_QUEUE_NUM_MAX) < VSND_QUEUE_SIZE) {
        return -5;
    }
    memset(page, 0, VSND_QUEUE_PAGE_BYTES);
    q->page = page;
    q->desc = (vsnd_desc_t *)(page + VSND_Q_DESC_OFF);
    q->avail = (vsnd_avail_t *)(page + VSND_Q_AVAIL_OFF);
    q->used = (vsnd_used_t *)(page + VSND_Q_USED_OFF);
    q->page_pa = vsnd_arena_pa(offset);
    q->avail_idx = 0;
    q->used_seen = 0;

    vsnd_reg_write(VSND_REG_QUEUE_NUM, VSND_QUEUE_SIZE);
    vsnd_reg_write(VSND_REG_QUEUE_DESC_LOW, (uint32_t)q->page_pa);
    vsnd_reg_write(VSND_REG_QUEUE_DESC_HIGH, (uint32_t)(q->page_pa >> 32));
    uint64_t avail_pa = q->page_pa + VSND_Q_AVAIL_OFF;
    uint64_t used_pa = q->page_pa + VSND_Q_USED_OFF;
    vsnd_reg_write(VSND_REG_QUEUE_DRIVER_LOW, (uint32_t)avail_pa);
    vsnd_reg_write(VSND_REG_QUEUE_DRIVER_HIGH, (uint32_t)(avail_pa >> 32));
    vsnd_reg_write(VSND_REG_QUEUE_DEVICE_LOW, (uint32_t)used_pa);
    vsnd_reg_write(VSND_REG_QUEUE_DEVICE_HIGH, (uint32_t)(used_pa >> 32));
    vsnd_reg_write(VSND_REG_QUEUE_READY, 1);
    return 0;
}

static void vsnd_push_avail(vsnd_vq_t *q, uint16_t desc_id) {
    uint16_t idx = q->avail_idx;
    q->avail->ring[idx % VSND_QUEUE_SIZE] = desc_id;
    vsnd_barrier();
    q->avail_idx = (uint16_t)(idx + 1U);
    q->avail->idx = q->avail_idx;
    vsnd_barrier();
}

static int vsnd_ctrl_send(const void *request, uint32_t request_len,
                          void *info, uint32_t info_len) {
    vsnd_vq_t *q = &g_vsnd.vq[VSND_VQ_CONTROL];
    uint8_t *req = (uint8_t *)vsnd_arena_at(VSND_ARENA_CTRL_BASE +
                                            VSND_CTRL_REQ_OFF);
    uint8_t *resp = (uint8_t *)vsnd_arena_at(VSND_ARENA_CTRL_BASE +
                                             VSND_CTRL_RESP_OFF);
    uint8_t *infop = (uint8_t *)vsnd_arena_at(VSND_ARENA_CTRL_BASE +
                                              VSND_CTRL_INFO_OFF);
    if (!request || request_len == 0 || request_len > VSND_CTRL_RESP_OFF ||
        info_len > 1024U) {
        return -22;
    }
    memcpy(req, request, request_len);
    memset(resp, 0, 4);
    if (info_len) {
        memset(infop, 0, info_len);
    }

    vsnd_desc_t *d = q->desc;
    d[0].addr = vsnd_arena_pa(VSND_ARENA_CTRL_BASE + VSND_CTRL_REQ_OFF);
    d[0].len = request_len;
    d[0].flags = VSND_DESC_F_NEXT;
    d[0].next = 1;
    d[1].addr = vsnd_arena_pa(VSND_ARENA_CTRL_BASE + VSND_CTRL_RESP_OFF);
    d[1].len = 4;
    d[1].flags = VSND_DESC_F_WRITE | (info ? VSND_DESC_F_NEXT : 0U);
    d[1].next = info ? 2U : 0U;
    if (info) {
        d[2].addr = vsnd_arena_pa(VSND_ARENA_CTRL_BASE + VSND_CTRL_INFO_OFF);
        d[2].len = info_len;
        d[2].flags = VSND_DESC_F_WRITE;
        d[2].next = 0;
    }
    vsnd_barrier();
    vsnd_push_avail(q, 0);
    vsnd_reg_write(VSND_REG_QUEUE_NOTIFY, VSND_VQ_CONTROL);

    unsigned int spins = 0;
    while (q->used->idx == q->used_seen) {
        vsnd_barrier();
        if (++spins > 10000000U) {
            return -110;
        }
    }
    vsnd_used_elem_t elem = q->used->ring[q->used_seen % VSND_QUEUE_SIZE];
    q->used_seen = (uint16_t)(q->used_seen + 1U);
    if (elem.id != 0) {
        return -5;
    }
    if (vsnd_get32(resp) != VSND_S_OK) {
        return -5;
    }
    if (info && info_len) {
        memcpy(info, infop, info_len);
    }
    return 0;
}

static void vsnd_put_xfer(unsigned int slot) {
    void *xfer = vsnd_arena_at(VSND_ARENA_META_BASE + VSND_META_XFER_OFF +
                               slot * VSND_XFER_STRIDE);
    vsnd_put32(xfer, g_vsnd.stream_id);
}

static uint8_t *vsnd_slot_pcm(unsigned int slot) {
    return (uint8_t *)vsnd_arena_at(VSND_ARENA_PCM_BASE +
                                    slot * VSND_PCM_PERIOD_BYTES);
}

static uint8_t *vsnd_slot_status(unsigned int slot) {
    return (uint8_t *)vsnd_arena_at(VSND_ARENA_META_BASE +
                                    VSND_META_STATUS_OFF +
                                    slot * VSND_STATUS_STRIDE);
}

static int vsnd_submit_slot(unsigned int slot) {
    vsnd_vq_t *q = &g_vsnd.vq[VSND_VQ_TX];
    unsigned int id = slot * 3U;
    uint64_t xfer_pa = vsnd_arena_pa(VSND_ARENA_META_BASE +
                                     VSND_META_XFER_OFF +
                                     slot * VSND_XFER_STRIDE);
    uint64_t pcm_pa = vsnd_arena_pa(VSND_ARENA_PCM_BASE +
                                    slot * VSND_PCM_PERIOD_BYTES);
    uint64_t status_pa = vsnd_arena_pa(VSND_ARENA_META_BASE +
                                       VSND_META_STATUS_OFF +
                                       slot * VSND_STATUS_STRIDE);

    vsnd_put_xfer(slot);
    memset(vsnd_slot_status(slot), 0, 8);
    vsnd_barrier();

    vsnd_desc_t *d = &q->desc[id];
    d[0].addr = xfer_pa;
    d[0].len = 4;
    d[0].flags = VSND_DESC_F_NEXT;
    d[0].next = (uint16_t)(id + 1U);
    d[1].addr = pcm_pa;
    d[1].len = g_vsnd.slot[slot].bytes;
    d[1].flags = VSND_DESC_F_NEXT;
    d[1].next = (uint16_t)(id + 2U);
    d[2].addr = status_pa;
    d[2].len = 8;
    d[2].flags = VSND_DESC_F_WRITE;
    d[2].next = 0;
    vsnd_barrier();

    vsnd_push_avail(q, (uint16_t)id);
    g_vsnd.slot[slot].state = VSND_SLOT_INFLIGHT;
    g_vsnd.submitted++;
    vsnd_reg_write(VSND_REG_QUEUE_NOTIFY, VSND_VQ_TX);
    return 0;
}

static int vsnd_reap_tx(void) {
    vsnd_vq_t *q = &g_vsnd.vq[VSND_VQ_TX];
    for (;;) {
        vsnd_barrier();
        if (q->used->idx == q->used_seen) {
            break;
        }
        vsnd_used_elem_t elem =
            q->used->ring[q->used_seen % VSND_QUEUE_SIZE];
        q->used_seen = (uint16_t)(q->used_seen + 1U);
        if ((elem.id % 3U) != 0U ||
            (elem.id / 3U) >= VSND_PERIODS) {
            vsnd_fail("bad tx completion");
            return -5;
        }
        unsigned int slot = elem.id / 3U;
        if (g_vsnd.slot[slot].state != VSND_SLOT_INFLIGHT) {
            vsnd_fail("unexpected tx completion");
            return -5;
        }
        uint32_t code = vsnd_get32(vsnd_slot_status(slot));
        g_vsnd.slot[slot].state = VSND_SLOT_FREE;
        if (code != VSND_S_OK) {
            vsnd_fail("pcm tx status error");
            return -5;
        }
        g_vsnd.completed++;
        g_vsnd.last_activity_ms = vsnd_now_ms();
    }
    return 0;
}

static unsigned int vsnd_queued_slots(void) {
    unsigned int count = 0;
    for (unsigned int i = 0; i < VSND_PERIODS; i++) {
        if (g_vsnd.slot[i].state != VSND_SLOT_FREE) {
            count++;
        }
    }
    return count;
}

static void vsnd_scale_copy(uint8_t *dst, const uint8_t *src, uint32_t bytes,
                            uint32_t volume) {
    if (volume >= 100U) {
        memcpy(dst, src, bytes);
        return;
    }
    if (volume == 0U) {
        memset(dst, 0, bytes);
        return;
    }
    for (uint32_t i = 0; i < bytes; i += 2U) {
        int16_t sample = (int16_t)((uint16_t)src[i] |
                                   ((uint16_t)src[i + 1U] << 8));
        int32_t scaled = ((int32_t)sample * (int32_t)volume) / 100;
        if (scaled > 32767) {
            scaled = 32767;
        } else if (scaled < -32768) {
            scaled = -32768;
        }
        uint16_t out = (uint16_t)(int16_t)scaled;
        dst[i] = (uint8_t)(out & 0xffU);
        dst[i + 1U] = (uint8_t)((out >> 8) & 0xffU);
    }
}

static int vsnd_select_stream(void) {
    uint32_t count = g_vsnd.streams;
    if (count == 0) {
        return -6;
    }
    if (count > VSND_MAX_STREAMS) {
        count = VSND_MAX_STREAMS;
    }

    uint8_t request[16];
    memset(request, 0, sizeof(request));
    vsnd_put32(request, VSND_R_PCM_INFO);
    vsnd_put32(request + 4, 0);
    vsnd_put32(request + 8, count);
    vsnd_put32(request + 12, VSND_PCM_INFO_SIZE);

    uint8_t infos[VSND_MAX_STREAMS * VSND_PCM_INFO_SIZE];
    memset(infos, 0, sizeof(infos));
    int rc = vsnd_ctrl_send(request, sizeof(request), infos,
                            count * VSND_PCM_INFO_SIZE);
    if (rc < 0) {
        return rc;
    }
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = infos + i * VSND_PCM_INFO_SIZE;
        uint32_t features = vsnd_get32(p + 4);
        uint64_t formats = vsnd_get64(p + 8);
        uint64_t rates = vsnd_get64(p + 16);
        uint8_t direction = p[24];
        uint8_t channels_min = p[25];
        uint8_t channels_max = p[26];
        if (direction != VSND_D_OUTPUT ||
            !(formats & (1ULL << VSND_PCM_FMT_S16)) ||
            !(rates & (1ULL << VSND_PCM_RATE_48000)) ||
            channels_min > 2U || channels_max < 2U) {
            continue;
        }
        g_vsnd.stream_id = i;
        g_vsnd.stream_features = features;
        return 0;
    }
    return -6;
}

static int vsnd_stream_start(void) {
    uint8_t cmd[8];
    memset(cmd, 0, sizeof(cmd));
    vsnd_put32(cmd, VSND_R_PCM_START);
    vsnd_put32(cmd + 4, g_vsnd.stream_id);
    return vsnd_ctrl_send(cmd, sizeof(cmd), 0, 0);
}

static int vsnd_configure_stream(void) {
    uint8_t request[24];
    memset(request, 0, sizeof(request));
    vsnd_put32(request, VSND_R_PCM_SET_PARAMS);
    vsnd_put32(request + 4, g_vsnd.stream_id);
    vsnd_put32(request + 8, VSND_PCM_BUFFER_BYTES);
    vsnd_put32(request + 12, VSND_PCM_PERIOD_BYTES);
    vsnd_put32(request + 16, 0);
    request[20] = 2;
    request[21] = VSND_PCM_FMT_S16;
    request[22] = VSND_PCM_RATE_48000;
    request[23] = 0;
    int rc = vsnd_ctrl_send(request, sizeof(request), 0, 0);
    if (rc < 0) {
        return rc;
    }

    uint8_t cmd[8];
    memset(cmd, 0, sizeof(cmd));
    vsnd_put32(cmd, VSND_R_PCM_PREPARE);
    vsnd_put32(cmd + 4, g_vsnd.stream_id);
    rc = vsnd_ctrl_send(cmd, sizeof(cmd), 0, 0);
    if (rc < 0) {
        return rc;
    }
    return vsnd_stream_start();
}

static int vsnd_bringup(void) {
    memset(&g_vsnd, 0, sizeof(g_vsnd));
    g_vsnd.volume = 50;
    g_vsnd.stage = VSND_STAGE_PROBE;
    vsnd_copy_str(g_vsnd.stage_name, "probe", sizeof(g_vsnd.stage_name));

    if (vsnd_probe() != 0) {
        vsnd_fail("no virtio-snd device");
        return -2;
    }
    void *arena = vsnd_dma_alloc(VSND_ARENA_BYTES, 4096);
    if (!arena) {
        vsnd_fail("dma alloc failed");
        return -12;
    }
    g_vsnd.arena = (uint8_t *)arena;
    g_vsnd.arena_pa = vsnd_phys(arena);
    if (!g_vsnd.arena_pa) {
        vsnd_fail("dma phys failed");
        return -12;
    }
    memset(arena, 0, VSND_ARENA_BYTES);
    vsnd_cache_flush((unsigned long)(uintptr_t)arena, VSND_ARENA_BYTES);

    uint32_t status = 0;
    vsnd_reg_write(VSND_REG_STATUS, 0);
    vsnd_barrier();
    status = VSND_STATUS_ACKNOWLEDGE;
    vsnd_reg_write(VSND_REG_STATUS, status);
    status |= VSND_STATUS_DRIVER;
    vsnd_reg_write(VSND_REG_STATUS, status);

    vsnd_reg_write(VSND_REG_DEVICE_FEATURES_SEL, 0);
    uint32_t features_lo = vsnd_reg_read(VSND_REG_DEVICE_FEATURES);
    vsnd_reg_write(VSND_REG_DEVICE_FEATURES_SEL, 1);
    uint32_t features_hi = vsnd_reg_read(VSND_REG_DEVICE_FEATURES);
    (void)features_lo;
    (void)VSND_SND_F_CTLS;
    if (!(features_hi & (1U << (VSND_F_VERSION_1_BIT - 32U)))) {
        vsnd_reg_write(VSND_REG_STATUS, status | VSND_STATUS_FAILED);
        vsnd_fail("missing VIRTIO_F_VERSION_1");
        return -38;
    }
    vsnd_reg_write(VSND_REG_DRIVER_FEATURES_SEL, 0);
    vsnd_reg_write(VSND_REG_DRIVER_FEATURES, 0);
    vsnd_reg_write(VSND_REG_DRIVER_FEATURES_SEL, 1);
    vsnd_reg_write(VSND_REG_DRIVER_FEATURES,
                   1U << (VSND_F_VERSION_1_BIT - 32U));
    vsnd_barrier();
    status |= VSND_STATUS_FEATURES_OK;
    vsnd_reg_write(VSND_REG_STATUS, status);
    vsnd_barrier();
    if (!(vsnd_reg_read(VSND_REG_STATUS) & VSND_STATUS_FEATURES_OK)) {
        vsnd_reg_write(VSND_REG_STATUS, status | VSND_STATUS_FAILED);
        vsnd_fail("features rejected");
        return -5;
    }

    for (unsigned int i = 0; i < VSND_VQ_MAX; i++) {
        if (vsnd_queue_setup(i) != 0) {
            vsnd_reg_write(VSND_REG_STATUS, status | VSND_STATUS_FAILED);
            vsnd_fail("queue setup failed");
            return -5;
        }
    }
    vsnd_barrier();
    status |= VSND_STATUS_DRIVER_OK;
    vsnd_reg_write(VSND_REG_STATUS, status);
    vsnd_barrier();

    g_vsnd.streams = vsnd_reg_read(VSND_REG_CONFIG + 4);
    if (vsnd_select_stream() != 0) {
        vsnd_fail("pcm info failed");
        return -6;
    }
    if (vsnd_configure_stream() != 0) {
        vsnd_fail("pcm configure failed");
        return -5;
    }

    g_vsnd.ready = 1;
    g_vsnd.running = 1;
    g_vsnd.accepting = 1;
    g_vsnd.stage = VSND_STAGE_READY;
    vsnd_copy_str(g_vsnd.stage_name, "ready", sizeof(g_vsnd.stage_name));
    g_vsnd.last_error[0] = 0;
    static const char ready_msg[] =
        "[vsnd] virtio-snd ready 48000Hz S16_LE stereo\n";
    vsnd_log(ready_msg, sizeof(ready_msg) - 1);
    return 0;
}

static int vsnd_init_impl(void) {
    if (g_vsnd.started && !g_vsnd.failed) {
        if (g_vsnd.ready && !g_vsnd.running) {
            if (vsnd_stream_start() < 0) {
                vsnd_fail("pcm restart failed");
                return -1;
            }
            g_vsnd.running = 1;
            g_vsnd.accepting = 1;
        }
        return 0;
    }
    int rc = vsnd_bringup();
    g_vsnd.started = 1;
    return rc;
}

static int vsnd_poll_impl(void) {
    if (!g_vsnd.started || g_vsnd.failed) {
        return -1;
    }
    if (vsnd_reap_tx() < 0) {
        return -1;
    }
    if (!g_vsnd.ready) {
        return 1;
    }
    return 0;
}

static int vsnd_write_impl(const void *pcm, unsigned int bytes) {
    if (!pcm || bytes == 0 || (bytes & 3U) != 0U ||
        bytes > VSND_PCM_PERIOD_BYTES) {
        return -22;
    }
    if (!g_vsnd.started || g_vsnd.failed) {
        return 0;
    }
    if (vsnd_reap_tx() < 0) {
        return -1;
    }
    if (!g_vsnd.ready) {
        return 0;
    }
    if (!g_vsnd.running) {
        if (vsnd_stream_start() < 0) {
            vsnd_fail("pcm restart failed");
            return -1;
        }
        g_vsnd.running = 1;
        g_vsnd.accepting = 1;
    }
    if (!g_vsnd.accepting) {
        return 0;
    }
    unsigned int slot = g_vsnd.write_at;
    if (g_vsnd.slot[slot].state != VSND_SLOT_FREE) {
        return 0;
    }
    vsnd_scale_copy(vsnd_slot_pcm(slot), (const uint8_t *)pcm, bytes,
                    g_vsnd.volume);
    g_vsnd.slot[slot].bytes = bytes;
    g_vsnd.write_at = (slot + 1U) % VSND_PERIODS;
    if (vsnd_submit_slot(slot) < 0) {
        return -1;
    }
    return (int)bytes;
}

static int vsnd_set_volume_impl(unsigned int percent) {
    if (!g_vsnd.started || g_vsnd.failed) {
        return -1;
    }
    if (percent > 100U) {
        return -1;
    }
    g_vsnd.volume = percent;
    return 0;
}

static int vsnd_drain_impl(void) {
    if (!g_vsnd.started || !g_vsnd.ready || g_vsnd.failed) {
        return 3;
    }
    if (vsnd_reap_tx() < 0) {
        return 3;
    }
    if (vsnd_queued_slots() != 0 || g_vsnd.submitted != g_vsnd.completed) {
        return 2;
    }
    if (g_vsnd.last_activity_ms > 0) {
        long now = vsnd_now_ms();
        if (now < g_vsnd.last_activity_ms ||
            now - g_vsnd.last_activity_ms < VSND_DRAIN_QUIET_MS) {
            return 2;
        }
    }
    return 1;
}

static int vsnd_stop_impl(void) {
    if (!g_vsnd.started) {
        return 0;
    }
    if (g_vsnd.failed) {
        return -1;
    }
    if (!g_vsnd.running) {
        g_vsnd.accepting = 0;
        return 0;
    }
    if (vsnd_reap_tx() < 0) {
        return -1;
    }
    uint8_t cmd[8];
    memset(cmd, 0, sizeof(cmd));
    vsnd_put32(cmd, VSND_R_PCM_STOP);
    vsnd_put32(cmd + 4, g_vsnd.stream_id);
    if (vsnd_ctrl_send(cmd, sizeof(cmd), 0, 0) < 0) {
        vsnd_fail("pcm stop failed");
        return -1;
    }
    g_vsnd.running = 0;
    g_vsnd.accepting = 0;
    return 0;
}

static int vsnd_get_status_impl(audio_status_t *out) {
    if (!out) {
        return -22;
    }
    memset(out, 0, sizeof(*out));
    out->sample_rate = 48000U;
    out->channels = 2U;
    out->bits = 16U;
    out->period_bytes = VSND_PCM_PERIOD_BYTES;
    out->buffer_bytes = VSND_PCM_BUFFER_BYTES;
    out->volume = g_vsnd.started ? g_vsnd.volume : 50U;
    if (g_vsnd.started) {
        out->submitted = g_vsnd.submitted;
        out->completed = g_vsnd.completed;
        out->queued = vsnd_queued_slots();
    }
    out->stage = g_vsnd.started ? g_vsnd.stage : VSND_STAGE_IDLE;
    out->failed = g_vsnd.failed ? 1U : 0U;
    out->ready = (g_vsnd.started && g_vsnd.ready && !g_vsnd.failed) ? 1U : 0U;
    out->error = g_vsnd.failed ? -1 : 0;
    vsnd_copy_str(out->stage_name,
                  g_vsnd.started && g_vsnd.stage_name[0]
                      ? g_vsnd.stage_name
                      : "idle",
                  sizeof(out->stage_name));
    vsnd_copy_str(out->last_error, g_vsnd.last_error,
                  sizeof(out->last_error));
    return 0;
}

const oa_audio_ops_t virtio_snd_ops = {
    .init = vsnd_init_impl,
    .poll = vsnd_poll_impl,
    .write = vsnd_write_impl,
    .set_volume = vsnd_set_volume_impl,
    .drain = vsnd_drain_impl,
    .stop = vsnd_stop_impl,
    .get_status = vsnd_get_status_impl,
};

#ifndef OA_AUDIO_OPS_ONLY
int audio_init(void) { return vsnd_init_impl(); }
int audio_poll(void) { return vsnd_poll_impl(); }
int audio_write(const void *pcm, unsigned int bytes) {
    return vsnd_write_impl(pcm, bytes);
}
int audio_set_volume(unsigned int percent) {
    return vsnd_set_volume_impl(percent);
}
int audio_drain(void) { return vsnd_drain_impl(); }
int audio_stop(void) { return vsnd_stop_impl(); }
int audio_get_status(audio_status_t *out) { return vsnd_get_status_impl(out); }
#endif
