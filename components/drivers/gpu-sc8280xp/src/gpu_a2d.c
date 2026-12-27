/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * SC8280XP / Adreno 690 A2D composition back end.
 *
 * Implements the vendor-neutral gpu.v1 composition ops (caps/fill/blit/sync)
 * on the A6xx A2D blitter: PKT4 register writes + CP_BLIT in a single IB.
 * Surfaces are linear ARGB8888 (FMT6_8_8_8_8_UNORM) addressed physically.
 */

#include "gpu_internal.h"

#include <string.h>

#define GPU_A2D_TEST_SIZE 32768u
#define GPU_A2D_TEST_W 64u
#define GPU_A2D_TEST_H 64u
#define GPU_A2D_TEST_PITCH (GPU_A2D_TEST_W * 4u)
#define GPU_A2D_TEST_SRC_OFF (GPU_A2D_TEST_W * GPU_A2D_TEST_H * 4u)

/* A2D register indices and fields (Mesa a6xx.xml). */
#define A2D_REG_GRAS_BLT_CNTL 0x00008400u
#define A2D_REG_GRAS_DEST_TL 0x00008405u
#define A2D_REG_RB_BLT_CNTL 0x00008c00u
#define A2D_REG_RB_DEST_INFO 0x00008c17u
#define A2D_REG_RB_CLEAR_COLOR_DW0 0x00008c2cu
#define A2D_REG_RB_CCU_CNTL 0x00008e07u
#define A2D_REG_SP_OUTPUT_INFO 0x0000acc0u
#define A2D_REG_TPL1_SRC_INFO 0x0000b4c0u
#define A2D_REG_TPL1_SRC_FLAG_BASE 0x0000b4cau
#define A2D_COLOR_FMT_UNORM8 0x30u
#define A2D_SET_MARKER_BLIT2DSCALE 0x0cu
#define A2D_BLIT_OP_SCALE 0x3u
#define A2D_BLT_CNTL_BASE \
    ((A2D_COLOR_FMT_UNORM8 << 8) | (0xfu << 20))
#define A2D_BLT_CNTL_ROT(rot) (A2D_BLT_CNTL_BASE | ((rot) & 0x7u))
#define A2D_BLT_CNTL_SOLID (A2D_BLT_CNTL_BASE | (1u << 7))
#define A2D_OUTPUT_INFO \
    ((A2D_COLOR_FMT_UNORM8 << 3) | (0xfu << 12))
#define A2D_DEST_INFO A2D_COLOR_FMT_UNORM8
#define A2D_SRC_INFO(filter) \
    (A2D_COLOR_FMT_UNORM8 | (((filter) & 1u) << 16) | (1u << 20) | \
     (1u << 22))
#define A2D_DEST_ALIGN 64u
#define A2D_PITCH_ALIGN 64u
#define A2D_XY_MAX 0x3fffU
#define A2D_SRC_COORD(v) (((uint32_t)(v) & 0x1ffffu) << 8)
#define A2D_SRC_SIZE(w, h) \
    (((uint32_t)(w) & 0x7fffu) | (((uint32_t)(h) & 0x7fffu) << 15))
#define A2D_SRC_PITCH(p) ((((uint32_t)(p) >> 6) & 0x7fffu) << 9)
#define A2D_DEST_PITCH(p) (((uint32_t)(p) >> 6) & 0xffffu)
#define A2D_PIXEL_SRC_OVER 0x3809c181u
#define A2D_CCU_CNTL_COLOR_OFFSET ((0x80000u >> 12) << 23)

#define A2D_CP_EVENT_WRITE 0x46u
#define A2D_CP_SET_MARKER 0x65u
#define A2D_CP_WAIT_FOR_IDLE 0x26u
#define A2D_CP_BLIT 0x2cu
#define A2D_EVENT_CCU_FLUSH_DEPTH_TS 0x1cu
#define A2D_EVENT_CCU_FLUSH_COLOR_TS 0x1du
#define A2D_EVENT_CCU_INVALIDATE_DEPTH 0x18u
#define A2D_EVENT_CCU_INVALIDATE_COLOR 0x19u
#define A2D_EVENT_CACHE_INVALIDATE 0x31u

typedef struct {
    uint32_t words[128];
    uint32_t count;
} pm4_ib_t;

#define A2D_BATCH_MAX 24u
#define A2D_BATCH_WORDS (A2D_BATCH_MAX * 128u)

typedef struct {
    bool blit;
    gpu_surface_t src;
    gpu_rect_t src_rect;
    gpu_surface_t dst;
    gpu_rect_t dst_rect;
    unsigned int color;
    unsigned int flags;
} a2d_op_t;

static a2d_op_t g_a2d_ops[A2D_BATCH_MAX];
static unsigned int g_a2d_op_count;
static uint32_t g_a2d_batch_words[A2D_BATCH_WORDS];

static gpu_dma_buf_t g_a2d_test;

static void ib_put(pm4_ib_t *ib, uint32_t value) {
    if (ib->count < 128u) {
        ib->words[ib->count] = value;
    }
    ib->count++;
}

static void ib_pkt4(pm4_ib_t *ib, uint32_t reg, uint32_t count) {
    ib_put(ib, gpu_pm4_pkt4(reg, count));
}

static void ib_pkt7(pm4_ib_t *ib, uint32_t opcode, uint32_t count) {
    ib_put(ib, gpu_pm4_pkt7(opcode, count));
}

static void ib_event_ts(pm4_ib_t *ib, uint32_t event) {
    uint64_t marker = gpu_scratch_pa() + 16u;
    ib_pkt7(ib, A2D_CP_EVENT_WRITE, 4);
    ib_put(ib, event | (1u << 30));
    ib_put(ib, (uint32_t)marker);
    ib_put(ib, (uint32_t)(marker >> 32));
    ib_put(ib, 0);
}

static void a2d_ib_prologue(pm4_ib_t *ib) {
    ib_event_ts(ib, A2D_EVENT_CCU_FLUSH_COLOR_TS);
    ib_event_ts(ib, A2D_EVENT_CCU_FLUSH_DEPTH_TS);
    ib_pkt7(ib, A2D_CP_EVENT_WRITE, 1);
    ib_put(ib, A2D_EVENT_CCU_INVALIDATE_COLOR);
    ib_pkt7(ib, A2D_CP_EVENT_WRITE, 1);
    ib_put(ib, A2D_EVENT_CCU_INVALIDATE_DEPTH);
    ib_pkt7(ib, A2D_CP_EVENT_WRITE, 1);
    ib_put(ib, A2D_EVENT_CACHE_INVALIDATE);
    ib_pkt7(ib, A2D_CP_SET_MARKER, 1);
    ib_put(ib, A2D_SET_MARKER_BLIT2DSCALE);
    ib_pkt7(ib, A2D_CP_WAIT_FOR_IDLE, 0);
    ib_pkt4(ib, A2D_REG_RB_CCU_CNTL, 1);
    ib_put(ib, A2D_CCU_CNTL_COLOR_OFFSET);
}

static void a2d_ib_trigger(pm4_ib_t *ib) {
    ib_pkt7(ib, A2D_CP_BLIT, 1);
    ib_put(ib, A2D_BLIT_OP_SCALE);
    ib_event_ts(ib, A2D_EVENT_CCU_FLUSH_COLOR_TS);
    ib_pkt7(ib, A2D_CP_WAIT_FOR_IDLE, 0);
}

static uint32_t a2d_xy(uint32_t x, uint32_t y) {
    return (x & A2D_XY_MAX) | ((y & A2D_XY_MAX) << 16);
}

static bool gpu_comp_surface_ok(const gpu_surface_t *s) {
    if (!s || s->format != GPU_FMT_ARGB8888) {
        return false;
    }
    if (s->width == 0 || s->height == 0 ||
        s->width > GPU_COMP_MAX_DIM || s->height > GPU_COMP_MAX_DIM) {
        return false;
    }
    if (s->phys == 0 || (s->phys & (A2D_DEST_ALIGN - 1u)) != 0) {
        return false;
    }
    if (s->stride == 0 || (s->stride & (A2D_PITCH_ALIGN - 1u)) != 0) {
        return false;
    }
    if ((uint64_t)s->width * 4ull > s->stride) {
        return false;
    }
    return true;
}

static bool gpu_comp_rect_ok(const gpu_rect_t *r, const gpu_surface_t *s) {
    if (!r || r->width == 0 || r->height == 0) {
        return false;
    }
    if ((uint64_t)r->x + r->width > s->width ||
        (uint64_t)r->y + r->height > s->height) {
        return false;
    }
    return true;
}

static int gpu_sc8280xp_comp_caps(int instance, gpu_comp_caps_t *out) {
    if (instance != 0 || !out) {
        return -22;
    }
    out->flags = GPU_COMP_FILL | GPU_COMP_COPY | GPU_COMP_SCALE |
                 GPU_COMP_BLEND | GPU_COMP_SYNC | GPU_COMP_ROTATE;
    out->formats = (1u << GPU_FMT_ARGB8888);
    out->max_width = GPU_COMP_MAX_DIM;
    out->max_height = GPU_COMP_MAX_DIM;
    out->align = A2D_DEST_ALIGN;
    out->reserved = 0;
    return 0;
}

static void a2d_build_fill_ib(pm4_ib_t *ib, const gpu_surface_t *dst,
                              const gpu_rect_t *rect, unsigned int color) {
    ib->count = 0;
    a2d_ib_prologue(ib);
    ib_pkt4(ib, A2D_REG_GRAS_DEST_TL, 2);
    ib_put(ib, a2d_xy(rect->x, rect->y));
    ib_put(ib, a2d_xy(rect->x + rect->width - 1u,
                      rect->y + rect->height - 1u));
    ib_pkt4(ib, A2D_REG_RB_CLEAR_COLOR_DW0, 4);
    ib_put(ib, color & 0xffu);
    ib_put(ib, (color >> 8) & 0xffu);
    ib_put(ib, (color >> 16) & 0xffu);
    ib_put(ib, (color >> 24) & 0xffu);
    ib_pkt4(ib, A2D_REG_RB_BLT_CNTL, 2);
    ib_put(ib, A2D_BLT_CNTL_SOLID);
    ib_put(ib, 0u);
    ib_pkt4(ib, A2D_REG_GRAS_BLT_CNTL, 1);
    ib_put(ib, A2D_BLT_CNTL_SOLID);
    ib_pkt4(ib, A2D_REG_SP_OUTPUT_INFO, 1);
    ib_put(ib, A2D_OUTPUT_INFO);
    ib_pkt4(ib, A2D_REG_RB_DEST_INFO, 4);
    ib_put(ib, A2D_DEST_INFO);
    ib_put(ib, (uint32_t)dst->phys);
    ib_put(ib, (uint32_t)(dst->phys >> 32));
    ib_put(ib, A2D_DEST_PITCH(dst->stride));
    a2d_ib_trigger(ib);
}

static void a2d_build_blit_ib(pm4_ib_t *ib, const gpu_surface_t *src,
                              const gpu_rect_t *src_rect,
                              const gpu_surface_t *dst,
                              const gpu_rect_t *dst_rect,
                              unsigned int flags) {
    unsigned int rot_flags = flags & GPU_BLIT_ROT_MASK;
    uint32_t filter = (flags & GPU_BLIT_BILINEAR) ? 1u : 0u;
    uint32_t pixel = (flags & GPU_BLIT_ALPHA) ? A2D_PIXEL_SRC_OVER : 0u;
    uint32_t rotate = 0;
    if (rot_flags == GPU_BLIT_ROT90) {
        rotate = 1;
    } else if (rot_flags == GPU_BLIT_ROT180) {
        rotate = 2;
    } else if (rot_flags == GPU_BLIT_ROT270) {
        rotate = 3;
    }
    uint32_t blt_cntl = A2D_BLT_CNTL_ROT(rotate);
    ib->count = 0;
    a2d_ib_prologue(ib);
    ib_pkt4(ib, A2D_REG_GRAS_BLT_CNTL, 7);
    ib_put(ib, blt_cntl);
    ib_put(ib, A2D_SRC_COORD(src_rect->x));
    ib_put(ib, A2D_SRC_COORD(src_rect->x + src_rect->width - 1u));
    ib_put(ib, A2D_SRC_COORD(src_rect->y));
    ib_put(ib, A2D_SRC_COORD(src_rect->y + src_rect->height - 1u));
    ib_put(ib, a2d_xy(dst_rect->x, dst_rect->y));
    ib_put(ib, a2d_xy(dst_rect->x + dst_rect->width - 1u,
                      dst_rect->y + dst_rect->height - 1u));
    ib_pkt4(ib, A2D_REG_RB_BLT_CNTL, 2);
    ib_put(ib, blt_cntl);
    ib_put(ib, pixel);
    ib_pkt4(ib, A2D_REG_SP_OUTPUT_INFO, 1);
    ib_put(ib, A2D_OUTPUT_INFO);
    ib_pkt4(ib, A2D_REG_TPL1_SRC_INFO, 5);
    ib_put(ib, A2D_SRC_INFO(filter));
    ib_put(ib, A2D_SRC_SIZE(src->width, src->height));
    ib_put(ib, (uint32_t)src->phys);
    ib_put(ib, (uint32_t)(src->phys >> 32));
    ib_put(ib, A2D_SRC_PITCH(src->stride));
    ib_pkt4(ib, A2D_REG_TPL1_SRC_FLAG_BASE, 3);
    ib_put(ib, 0u);
    ib_put(ib, 0u);
    ib_put(ib, 0u);
    ib_pkt4(ib, A2D_REG_RB_DEST_INFO, 4);
    ib_put(ib, A2D_DEST_INFO);
    ib_put(ib, (uint32_t)dst->phys);
    ib_put(ib, (uint32_t)(dst->phys >> 32));
    ib_put(ib, A2D_DEST_PITCH(dst->stride));
    a2d_ib_trigger(ib);
}

static int a2d_flush_ops(void) {
    if (g_a2d_op_count == 0) {
        return 0;
    }
    uint32_t total = 0;
    for (unsigned int i = 0; i < g_a2d_op_count; i++) {
        const a2d_op_t *op = &g_a2d_ops[i];
        pm4_ib_t ib;
        if (op->blit) {
            a2d_build_blit_ib(&ib, &op->src, &op->src_rect, &op->dst,
                              &op->dst_rect, op->flags);
        } else {
            a2d_build_fill_ib(&ib, &op->dst, &op->dst_rect, op->color);
        }
        if (ib.count > 128u || total + ib.count > A2D_BATCH_WORDS) {
            g_a2d_op_count = 0;
            return -22;
        }
        memcpy(g_a2d_batch_words + total, ib.words,
               (unsigned long)ib.count * sizeof(uint32_t));
        total += ib.count;
    }
    g_a2d_op_count = 0;
    return gpu_submit_ib(g_a2d_batch_words, total) == 0 ? 0 : -1;
}

static int a2d_queue_op(const a2d_op_t *op) {
    if (g_a2d_op_count >= A2D_BATCH_MAX) {
        int rc = a2d_flush_ops();
        if (rc != 0) {
            return rc;
        }
    }
    g_a2d_ops[g_a2d_op_count++] = *op;
    return 0;
}

static int gpu_sc8280xp_comp_fill(int instance, const gpu_surface_t *dst,
                                  const gpu_rect_t *rect,
                                  unsigned int color) {
    if (instance != 0) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    if (!gpu_comp_surface_ok(dst) || !gpu_comp_rect_ok(rect, dst) ||
        (dst->stride >> 6) > 0xffffu) {
        return -22;
    }
    a2d_op_t op;
    memset(&op, 0, sizeof(op));
    op.blit = false;
    op.dst = *dst;
    op.dst_rect = *rect;
    op.color = color;
    return a2d_queue_op(&op);
}

static int gpu_sc8280xp_comp_blit(int instance, const gpu_surface_t *src,
                                  const gpu_rect_t *src_rect,
                                  const gpu_surface_t *dst,
                                  const gpu_rect_t *dst_rect,
                                  unsigned int flags) {
    if (instance != 0) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    if (flags &
        ~(GPU_BLIT_ALPHA | GPU_BLIT_BILINEAR | GPU_BLIT_ROT_MASK)) {
        return -22;
    }
    unsigned int rot_flags = flags & GPU_BLIT_ROT_MASK;
    if (rot_flags != 0 && (rot_flags & (rot_flags - 1u)) != 0) {
        return -22;
    }
    if (!gpu_comp_surface_ok(src) || !gpu_comp_surface_ok(dst) ||
        !gpu_comp_rect_ok(src_rect, src) ||
        !gpu_comp_rect_ok(dst_rect, dst)) {
        return -22;
    }
    if ((src->stride >> 6) > 0x7fffu || (dst->stride >> 6) > 0xffffu) {
        return -22;
    }
    a2d_op_t op;
    memset(&op, 0, sizeof(op));
    op.blit = true;
    op.src = *src;
    op.src_rect = *src_rect;
    op.dst = *dst;
    op.dst_rect = *dst_rect;
    op.flags = flags;
    return a2d_queue_op(&op);
}

static int gpu_sc8280xp_comp_sync(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    return a2d_flush_ops();
}

const oa_gpu_comp_ops_t gpu_sc8280xp_comp_ops = {
    .caps = gpu_sc8280xp_comp_caps,
    .fill = gpu_sc8280xp_comp_fill,
    .blit = gpu_sc8280xp_comp_blit,
    .sync = gpu_sc8280xp_comp_sync,
};

int gpu_a2d_selftest(void) {
    if (!g_a2d_test.va &&
        gpu_dma_alloc(&g_a2d_test, GPU_A2D_TEST_SIZE, "a2d-test") != 0) {
        return -1;
    }
    gpu_comp_caps_t caps;
    if (gpu_sc8280xp_comp_caps(0, &caps) != 0) {
        return -1;
    }
    memset(g_a2d_test.va, 0, g_a2d_test.size);
    gpu_surface_t dst = {
        .phys = g_a2d_test.pa,
        .width = GPU_A2D_TEST_W,
        .height = GPU_A2D_TEST_H,
        .stride = GPU_A2D_TEST_PITCH,
        .format = GPU_FMT_ARGB8888,
    };
    gpu_surface_t src = dst;
    src.phys = g_a2d_test.pa + GPU_A2D_TEST_SRC_OFF;
    gpu_rect_t full = {0, 0, GPU_A2D_TEST_W, GPU_A2D_TEST_H};
    volatile uint32_t *dmem = (volatile uint32_t *)g_a2d_test.va;
    const uint32_t npix = GPU_A2D_TEST_W * GPU_A2D_TEST_H;

    const uint32_t fill_color = 0x11223344u;
    uint32_t bad = 0;
    int rc = gpu_sc8280xp_comp_fill(0, &dst, &full, fill_color);
    if (rc == 0) {
        rc = gpu_sc8280xp_comp_sync(0);
    }
    if (rc == 0) {
        for (uint32_t i = 0; i < npix; i++) {
            if (dmem[i] != fill_color) {
                bad = i + 1u;
                break;
            }
        }
    }
    gpu_log("a2d comp fill %s caps=0x%x px=%u/%u first=0x%08x\n",
            rc == 0 && bad == 0 ? "ok" : "failed", caps.flags, npix, bad,
            dmem[0]);
    if (rc != 0 || bad != 0) {
        return -1;
    }

    const uint32_t copy_color = 0x55667788u;
    bad = 0;
    rc = gpu_sc8280xp_comp_fill(0, &src, &full, copy_color);
    if (rc == 0) {
        rc = gpu_sc8280xp_comp_blit(0, &src, &full, &dst, &full, 0);
    }
    if (rc == 0) {
        rc = gpu_sc8280xp_comp_sync(0);
    }
    if (rc == 0) {
        for (uint32_t i = 0; i < npix; i++) {
            if (dmem[i] != copy_color) {
                bad = i + 1u;
                break;
            }
        }
    }
    gpu_log("a2d comp copy %s px=%u/%u first=0x%08x\n",
            rc == 0 && bad == 0 ? "ok" : "failed", npix, bad, dmem[0]);
    if (rc != 0 || bad != 0) {
        return -1;
    }

    const uint32_t dst_color = 0xff0000ffu;
    const uint32_t src_color = 0x80ff0000u;
    rc = gpu_sc8280xp_comp_fill(0, &dst, &full, dst_color);
    if (rc == 0) {
        rc = gpu_sc8280xp_comp_fill(0, &src, &full, src_color);
    }
    if (rc == 0) {
        rc = gpu_sc8280xp_comp_blit(0, &src, &full, &dst, &full,
                                    GPU_BLIT_ALPHA);
    }
    if (rc == 0) {
        rc = gpu_sc8280xp_comp_sync(0);
    }
    uint32_t px = dmem[0];
    uint32_t r = (px >> 16) & 0xffu;
    uint32_t g = (px >> 8) & 0xffu;
    uint32_t b = px & 0xffu;
    uint32_t a = (px >> 24) & 0xffu;
    bool blend_ok = rc == 0 && r + 2u >= 128u && r <= 130u && g <= 3u &&
                    b + 2u >= 127u && b <= 129u && a >= 253u;
    gpu_log("a2d comp blend %s rgba=%08x\n", blend_ok ? "ok" : "failed", px);
    return blend_ok ? 0 : -1;
}
