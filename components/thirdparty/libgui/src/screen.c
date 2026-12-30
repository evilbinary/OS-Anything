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
