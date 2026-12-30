/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Headless libgui compatibility layer for SDL2/SDL1 yiyiya backends.
 * The real YiYiYa libgui talks to /dev/fb and xwin syscalls; in OS-Anything
 * EL0 there is no xwin syscall ABI, so this shim provides the same screen
 * API backed by a fixed 320x180 ARGB8888 memory framebuffer.
 */

#include "screen.h"

#include <string.h>

#define OSA_SCREEN_WIDTH 320
#define OSA_SCREEN_HEIGHT 180

static screen_info_t gscreen;
static u32 gscreen_pixels[OSA_SCREEN_WIDTH * OSA_SCREEN_HEIGHT];
static int gscreen_ready;

static void screen_reset_info(screen_mode_t mode) {
    memset(&gscreen, 0, sizeof(gscreen));
    gscreen.width = OSA_SCREEN_WIDTH;
    gscreen.height = OSA_SCREEN_HEIGHT;
    gscreen.bpp = 32;
    gscreen.buffer = gscreen_pixels;
    gscreen.pbuffer = gscreen_pixels;
    gscreen.buffer_length = (u32)sizeof(gscreen_pixels);
    gscreen.fd = -1;
    gscreen.screen_mode = mode;
    gscreen.canvas_fmt = FB_FMT_ARGB8888;
    gscreen.fb.width = OSA_SCREEN_WIDTH;
    gscreen.fb.height = OSA_SCREEN_HEIGHT;
    gscreen.fb.bpp = 32;
    gscreen.fb.frambuffer = gscreen_pixels;
    gscreen.fb.framebuffer_count = 1;
    gscreen.fb.framebuffer_length = (u32)sizeof(gscreen_pixels);
    gscreen.fb.format = FB_FMT_ARGB8888;
    gscreen.fb.inited = 1;
    memset(gscreen_pixels, 0, sizeof(gscreen_pixels));
}

void screen_init_with_mode(screen_mode_t mode) {
    screen_reset_info(mode);
    gscreen_ready = 1;
}

void screen_init(void) {
    screen_init_with_mode(SCREEN_MODE_FB);
}

void screen_init_buffer(void) {
    screen_init_with_mode(SCREEN_MODE_FB);
}

screen_info_t *screen_info(void) {
    if (!gscreen_ready) {
        screen_init();
    }
    return &gscreen;
}

void screen_flush(void) {
}

void screen_set_title(const char *title) {
    (void)title;
}

void screen_set_size(u32 width, u32 height) {
    (void)width;
    (void)height;
}

screen_mode_t screen_get_mode(void) {
    return screen_info()->screen_mode;
}

void screen_fill_rect(i32 x, i32 y, i32 w, i32 h, u32 color) {
    screen_info_t *screen = screen_info();
    if (!screen->buffer || w <= 0 || h <= 0) {
        return;
    }
    i32 x0 = x < 0 ? 0 : x;
    i32 y0 = y < 0 ? 0 : y;
    i32 x1 = x + w;
    i32 y1 = y + h;
    if (x1 > (i32)screen->width) x1 = (i32)screen->width;
    if (y1 > (i32)screen->height) y1 = (i32)screen->height;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    u32 c = color | 0xFF000000u;
    for (i32 row = y0; row < y1; row++) {
        u32 *dst = screen->buffer + (u32)row * (u32)screen->width + (u32)x0;
        for (i32 col = x0; col < x1; col++) {
            dst[col - x0] = c;
        }
    }
}

void screen_show_bitmap(i32 x, i32 y, i32 width, i32 height, bitmap_t *bitmap) {
    screen_info_t *screen = screen_info();
    if (!screen->buffer || !bitmap || !bitmap->bits || width <= 0 || height <= 0) {
        return;
    }
    i32 w = bitmap->w < width ? bitmap->w : width;
    i32 h = bitmap->h < height ? bitmap->h : height;
    if (w <= 0 || h <= 0) {
        return;
    }
    i32 x0 = x < 0 ? 0 : x;
    i32 y0 = y < 0 ? 0 : y;
    i32 x1 = x + w;
    i32 y1 = y + h;
    if (x1 > (i32)screen->width) x1 = (i32)screen->width;
    if (y1 > (i32)screen->height) y1 = (i32)screen->height;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (i32 row = y0; row < y1; row++) {
        u32 *dst = screen->buffer + (u32)row * (u32)screen->width;
        if (bitmap->bitperpixel == 32) {
            u32 *src = (u32 *)bitmap->bits + (u32)(row - y) * (u32)bitmap->w;
            for (i32 col = x0; col < x1; col++) {
                dst[col] = src[col - x];
            }
        } else if (bitmap->bitperpixel == 16) {
            u16 *src = (u16 *)bitmap->bits + (u32)(row - y) * (u32)bitmap->w;
            for (i32 col = x0; col < x1; col++) {
                u16 p = src[col - x];
                u32 r = ((p >> 11) & 0x1f) << 3;
                u32 g = ((p >> 5) & 0x3f) << 2;
                u32 b = (p & 0x1f) << 3;
                dst[col] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}
