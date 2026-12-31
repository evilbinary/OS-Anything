/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly display.v1 driver.  The framebuffer lives at a fixed address
 * in the module's linear memory (below the 0x48000000 user window and above
 * the 64 MiB pmm pool) so the host runtime can read it directly.  Flush
 * notifies the host through the oa.display_present import.
 */

#include "display.h"

#include <stdint.h>

#define DISPLAY_WASM_FB_BASE 0x40000000UL
#define DISPLAY_WASM_MAX_WIDTH 1280U
#define DISPLAY_WASM_MAX_HEIGHT 800U
#define DISPLAY_WASM_BPP 32U
#define DISPLAY_WASM_DEFAULT_WIDTH 1280U
#define DISPLAY_WASM_DEFAULT_HEIGHT 800U
#define DISPLAY_WASM_HANDLES 8

extern long oa_host_display_present(const void *pixels, unsigned int width,
                                    unsigned int height, unsigned int pitch)
    __attribute__((import_module("oa"), import_name("display_present")));

static uint32_t *g_fb = (uint32_t *)(uintptr_t)DISPLAY_WASM_FB_BASE;
static int g_handles[DISPLAY_WASM_HANDLES];
static unsigned int g_width = DISPLAY_WASM_DEFAULT_WIDTH;
static unsigned int g_height = DISPLAY_WASM_DEFAULT_HEIGHT;
static unsigned int g_pitch = DISPLAY_WASM_DEFAULT_WIDTH * 4U;
static unsigned int g_fb_size =
    DISPLAY_WASM_DEFAULT_WIDTH * DISPLAY_WASM_DEFAULT_HEIGHT * 4U;

static int wasm_handle_ok(int dev) {
    return dev >= 0 && dev < DISPLAY_WASM_HANDLES && g_handles[dev];
}

static int wasm_name_ok(const char *name) {
    if (!name || !name[0]) {
        return 1;
    }
    static const char *const names[] = {
        "display", "display0", "display-wasm", "fb0", "wasm", "wasm0", "0",
    };
    for (unsigned int i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        const char *a = name;
        const char *b = names[i];
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if (*a == 0 && *b == 0) {
            return 1;
        }
    }
    return 0;
}

static void wasm_fill_rect(unsigned int x, unsigned int y, unsigned int width,
                           unsigned int height, unsigned int rgb888) {
    if (width == 0 || height == 0 || x >= g_width || y >= g_height) {
        return;
    }
    if (width > g_width - x) {
        width = g_width - x;
    }
    if (height > g_height - y) {
        height = g_height - y;
    }
    uint32_t pixel = 0xff000000U | (rgb888 & 0x00ffffffU);
    for (unsigned int row = 0; row < height; row++) {
        uint32_t *dst =
            (uint32_t *)((unsigned char *)g_fb +
                         (unsigned long)(y + row) * g_pitch) +
            x;
        for (unsigned int col = 0; col < width; col++) {
            dst[col] = pixel;
        }
    }
}

int display_open(const char *name) {
    if (!wasm_name_ok(name)) {
        return -2;
    }
    for (int i = 0; i < DISPLAY_WASM_HANDLES; i++) {
        if (!g_handles[i]) {
            g_handles[i] = 1;
            return i;
        }
    }
    return -12;
}

int display_close(int dev) {
    if (!wasm_handle_ok(dev)) {
        return -22;
    }
    g_handles[dev] = 0;
    return 0;
}

int display_info(int dev, display_info_t *out) {
    if (!wasm_handle_ok(dev) || !out) {
        return -22;
    }
    out->width = g_width;
    out->height = g_height;
    out->bpp = DISPLAY_WASM_BPP;
    out->pitch = g_pitch;
    out->format = OA_DISPLAY_FMT_ARGB8888;
    out->fb_phys = (unsigned int)DISPLAY_WASM_FB_BASE;
    out->fb_size = g_fb_size;
    return 0;
}

void *display_map(int dev, unsigned long *size) {
    if (!wasm_handle_ok(dev)) {
        return 0;
    }
    if (size) {
        *size = g_fb_size;
    }
    return g_fb;
}

int display_unmap(int dev) {
    return wasm_handle_ok(dev) ? 0 : -22;
}

int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp) {
    if (!wasm_handle_ok(dev) || width == 0 || height == 0 ||
        width > DISPLAY_WASM_MAX_WIDTH || height > DISPLAY_WASM_MAX_HEIGHT ||
        bpp != DISPLAY_WASM_BPP) {
        return -22;
    }
    g_width = width;
    g_height = height;
    g_pitch = width * 4U;
    g_fb_size = g_pitch * height;
    return 0;
}

int display_fill(int dev, unsigned int rgb888) {
    if (!wasm_handle_ok(dev)) {
        return -22;
    }
    wasm_fill_rect(0, 0, g_width, g_height, rgb888);
    return 0;
}

int display_fill_rect(int dev, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height,
                      unsigned int rgb888) {
    if (!wasm_handle_ok(dev)) {
        return -22;
    }
    wasm_fill_rect(x, y, width, height, rgb888);
    return 0;
}

int display_flush(int dev) {
    if (!wasm_handle_ok(dev)) {
        return -22;
    }
    return (int)oa_host_display_present(g_fb, g_width, g_height, g_pitch);
}

int display_flush_rect(int dev, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height) {
    (void)x;
    (void)y;
    if (!wasm_handle_ok(dev) || width == 0 || height == 0) {
        return -22;
    }
    return (int)oa_host_display_present(g_fb, g_width, g_height, g_pitch);
}
