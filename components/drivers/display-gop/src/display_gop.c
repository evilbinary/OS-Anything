/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP / MateBook E Go (gaokun3) display.v1 EL0 driver using the UEFI GOP
 * linear framebuffer described by mainline sc8280xp-huawei-gaokun3.dts
 * chosen/framebuffer0:
 *
 *   reg    = <0x0 0xc6200000 0x0 0x02400000>;
 *   width  = <1600>; height = <2560>; stride = <(1600 * 4)>;
 *   format = "a8r8g8b8";
 *
 * UEFI GOP reports the panel rotated as 2560x1600 ppsl=2560 and may return
 * FrameBufferBase == 0; the linear framebuffer behind it is the DTS portrait
 * 1600x2560 surface at 0xC6200000 with 1600*4 = 6400 byte rows.  Using the
 * GOP landscape geometry/wrong stride makes rows land 1.6 panel rows apart
 * (visible as striped green squares), so the EL0 driver uses the actual
 * chosen/framebuffer0 geometry.  The framebuffer is mapped Device-nGnRnE via
 * rt_map_device() so EL0 stores bypass the CPU D-cache.
 */

#include "display_ops.h"
#include "runtime.h"

typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

#define GOP_FB_ADDR 0xC6200000UL
#define GOP_FB_SIZE 0x02400000UL
#define GOP_WIDTH 1600U
#define GOP_HEIGHT 2560U
#define GOP_BPP 32U
#define GOP_PITCH (GOP_WIDTH * 4U)


typedef struct {
    int ready;
    u32 width;
    u32 height;
    u32 bpp;
    u32 pitch;
    u32 format;
    u32 fb_phys;
    u32 fb_size;
    unsigned long map_va;
    unsigned long map_size;
    u8 *fb;
} gop_display_t;

static gop_display_t g_display;

static int gop_init(int instance) {
    if (instance != 0) {
        return -22;
    }
    if (g_display.ready) {
        return 0;
    }
    unsigned long map_size =
        (GOP_FB_SIZE + 4095UL) & ~4095UL;
    /* The framebuffer is DRAM written by EL0.  Map it Normal non-cacheable
     * rather than Device: Device memory rejects unaligned accesses, and
     * compiler-vectorized pixel loops legitimately issue 16-byte stores at
     * 4-byte-aligned scanline offsets (e.g. fill_rect at x=3), which would
     * otherwise raise an alignment fault. */
    long mapped = rt_map_noncache(GOP_FB_ADDR, map_size);
    if (mapped <= 0) {
        mapped = rt_map_device(GOP_FB_ADDR, map_size);
    }
    if (mapped <= 0) {
        return -12;
    }
    g_display.ready = 1;
    g_display.width = GOP_WIDTH;
    g_display.height = GOP_HEIGHT;
    g_display.bpp = GOP_BPP;
    g_display.pitch = GOP_PITCH;
    g_display.format = OA_DISPLAY_FMT_ARGB8888;
    g_display.fb_phys = (u32)GOP_FB_ADDR;
    g_display.fb_size = (u32)GOP_FB_SIZE;
    g_display.map_va = (unsigned long)mapped;
    g_display.map_size = map_size;
    g_display.fb = (u8 *)mapped;
    return 0;
}

static int gop_info(int instance, display_info_t *out) {
    if (instance != 0 || !out || !g_display.ready) {
        return -22;
    }
    out->width = g_display.width;
    out->height = g_display.height;
    out->bpp = g_display.bpp;
    out->pitch = g_display.pitch;
    out->format = g_display.format;
    out->fb_phys = g_display.fb_phys;
    out->fb_size = g_display.fb_size;
    return 0;
}

static int gop_set_mode(int instance, u32 width, u32 height, u32 bpp) {
    if (instance != 0 || width == 0 || height == 0) {
        return -22;
    }
    if (bpp != 16U && bpp != 24U && bpp != 32U) {
        return -22;
    }
    /* The UEFI GOP scanout mode is fixed during early bring-up; only the
     * firmware-owned native mode is accepted. */
    if (width == GOP_WIDTH && height == GOP_HEIGHT && bpp == GOP_BPP) {
        return 0;
    }
    return -22;
}

static int gop_fill_rect(int instance, u32 x, u32 y, u32 width, u32 height,
                         u32 rgb888) {
    if (instance != 0 || !g_display.ready || !g_display.fb ||
        width == 0 || height == 0) {
        return -22;
    }
    if (x >= g_display.width || y >= g_display.height) {
        return 0;
    }
    if (width > g_display.width - x) {
        width = g_display.width - x;
    }
    if (height > g_display.height - y) {
        height = g_display.height - y;
    }
    u32 pixel = 0xFF000000U | (rgb888 & 0x00FFFFFFU);
    for (u32 row = 0; row < height; row++) {
        u32 *dst = (u32 *)(g_display.fb +
                           (u64)(y + row) * g_display.pitch) + x;
        for (u32 col = 0; col < width; col++) {
            dst[col] = pixel;
        }
    }
    return 0;
}

static int gop_fill(int instance, u32 rgb888) {
    if (instance != 0 || !g_display.ready) {
        return -22;
    }
    return gop_fill_rect(0, 0, 0, g_display.width, g_display.height, rgb888);
}

static int gop_flush(int instance) {
    if (instance != 0 || !g_display.ready) {
        return -22;
    }
    /* Device mapping writes are committed before the instruction barrier. */
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

static int gop_flush_rect(int instance, u32 x, u32 y, u32 width, u32 height) {
    if (instance != 0 || !g_display.ready || width == 0 || height == 0) {
        return -22;
    }
    if (x >= g_display.width || y >= g_display.height) {
        return 0;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    return 0;
}

const oa_display_ops_t display_gop_ops = {
    .init = gop_init,
    .info = gop_info,
    .set_mode = gop_set_mode,
    .fill = gop_fill,
    .fill_rect = gop_fill_rect,
    .flush = gop_flush,
    .flush_rect = gop_flush_rect,
};

#ifndef OA_DISPLAY_OPS_ONLY
static int g_display_gop_open;

int display_open(const char *name) {
    (void)name;
    if (display_gop_ops.init(0) != 0) {
        return -2;
    }
    if (g_display_gop_open) {
        return -12;
    }
    g_display_gop_open = 1;
    return 0;
}

int display_close(int dev) {
    if (dev != 0 || !g_display_gop_open) {
        return -22;
    }
    g_display_gop_open = 0;
    return 0;
}

int display_info(int dev, display_info_t *out) {
    return dev == 0 && g_display_gop_open
               ? display_gop_ops.info(0, out)
               : -22;
}

void *display_map(int dev, unsigned long *size) {
    if (dev != 0 || !g_display_gop_open || !g_display.fb) {
        return 0;
    }
    if (size) {
        *size = g_display.fb_size;
    }
    return g_display.fb;
}

int display_unmap(int dev) {
    return dev == 0 && g_display_gop_open ? 0 : -22;
}

int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp) {
    return dev == 0 && g_display_gop_open
               ? display_gop_ops.set_mode(0, width, height, bpp)
               : -22;
}

int display_fill(int dev, unsigned int rgb888) {
    return dev == 0 && g_display_gop_open
               ? display_gop_ops.fill(0, rgb888)
               : -22;
}

int display_fill_rect(int dev, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height,
                      unsigned int rgb888) {
    return dev == 0 && g_display_gop_open
               ? display_gop_ops.fill_rect(0, x, y, width, height, rgb888)
               : -22;
}

int display_flush(int dev) {
    return dev == 0 && g_display_gop_open
               ? display_gop_ops.flush(0)
               : -22;
}

int display_flush_rect(int dev, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height) {
    return dev == 0 && g_display_gop_open
               ? display_gop_ops.flush_rect(0, x, y, width, height)
               : -22;
}
#endif /* OA_DISPLAY_OPS_ONLY */
