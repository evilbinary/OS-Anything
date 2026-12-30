/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Minimal framebuffer console for SC8280XP MateBook E Go diagnostics.
 * Framebuffer geometry follows mainline gaokun3 chosen/framebuffer0:
 *   0xC6200000, 1600x2560, stride 6400, ARGB8888.
 * Draws 8x16 ASCII glyphs scaled 2x (100 columns x 80 rows).
 */

#include "fb_console.h"

#include "ascii_font8x16.h"
#include "runtime.h"

#define FB_PHYS 0xC6200000UL
#define FB_SIZE 0x02400000UL
#define FB_WIDTH 1600u
#define FB_HEIGHT 2560u
#define FB_STRIDE 6400u
#define FB_SCALE 2u
#define FB_CHAR_W (8u * FB_SCALE)
#define FB_CHAR_H (16u * FB_SCALE)
#define FB_COLS (FB_WIDTH / FB_CHAR_W)
#define FB_ROWS (FB_HEIGHT / FB_CHAR_H)
#define FB_BG 0xFF0A1018u
#define FB_FG 0xFFF5F7FAu

static volatile unsigned char *g_fb;
static int g_ready;
static unsigned int g_col;
static unsigned int g_row;

static inline void fb_put_pixel(unsigned int x, unsigned int y,
                                unsigned int color) {
    if (x >= FB_WIDTH || y >= FB_HEIGHT) {
        return;
    }
    volatile unsigned int *p =
        (volatile unsigned int *)(g_fb + (unsigned long)y * FB_STRIDE) + x;
    *p = color;
}

static void fb_fill_screen(unsigned int color) {
    for (unsigned int y = 0; y < FB_HEIGHT; y++) {
        volatile unsigned int *row =
            (volatile unsigned int *)(g_fb + (unsigned long)y * FB_STRIDE);
        for (unsigned int x = 0; x < FB_WIDTH; x++) {
            row[x] = color;
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void fb_clear_row(unsigned int row) {
    unsigned int y0 = row * FB_CHAR_H;
    for (unsigned int y = y0; y < y0 + FB_CHAR_H && y < FB_HEIGHT; y++) {
        volatile unsigned int *p =
            (volatile unsigned int *)(g_fb + (unsigned long)y * FB_STRIDE);
        for (unsigned int x = 0; x < FB_WIDTH; x++) {
            p[x] = FB_BG;
        }
    }
}

static void fb_scroll(void) {
    unsigned long bytes = (unsigned long)(FB_ROWS - 1u) * FB_CHAR_H *
                          FB_STRIDE;
    unsigned char *base = (unsigned char *)(unsigned long)g_fb;
    unsigned char *src = base + (unsigned long)FB_CHAR_H * FB_STRIDE;
    for (unsigned long i = 0; i < bytes; i++) {
        volatile unsigned char *d = (volatile unsigned char *)(base + i);
        volatile unsigned char *s = (volatile unsigned char *)(src + i);
        *d = *s;
    }
    g_row = FB_ROWS - 1u;
    fb_clear_row(g_row);
}

static void fb_draw_char(unsigned int col, unsigned int row, char ch) {
    unsigned int idx = (unsigned char)ch;
    if (idx < 32u || idx > 126u) {
        idx = '?';
    }
    const unsigned char *glyph = gfx_font8x16[idx - 32u];
    unsigned int x0 = col * FB_CHAR_W;
    unsigned int y0 = row * FB_CHAR_H;
    for (unsigned int gy = 0; gy < 16u; gy++) {
        unsigned char bits = glyph[gy];
        for (unsigned int gx = 0; gx < 8u; gx++) {
            unsigned int color = (bits & (0x80u >> gx)) ? FB_FG : FB_BG;
            for (unsigned int sy = 0; sy < FB_SCALE; sy++) {
                for (unsigned int sx = 0; sx < FB_SCALE; sx++) {
                    fb_put_pixel(x0 + gx * FB_SCALE + sx,
                                 y0 + gy * FB_SCALE + sy, color);
                }
            }
        }
    }
}

static void fb_newline(void) {
    g_col = 0;
    g_row++;
    if (g_row >= FB_ROWS) {
        fb_scroll();
    }
}

int fb_console_init(int enable) {
    if (!enable && !g_ready) {
        return 0;
    }
    if (g_ready) {
        return 0;
    }
    long mapped = rt_map_device(FB_PHYS, FB_SIZE);
    if (mapped <= 0) {
        return -1;
    }
    g_fb = (volatile unsigned char *)(unsigned long)mapped;
    g_col = 0;
    g_row = 0;
    g_ready = 1;
    fb_fill_screen(FB_BG);
    return 0;
}

void fb_console_write(const char *text, unsigned long len) {
    if (!g_ready || !text) {
        return;
    }
    for (unsigned long i = 0; i < len; i++) {
        char c = text[i];
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            fb_newline();
            continue;
        }
        if (c == '\b') {
            if (g_col > 0) {
                g_col--;
            }
            continue;
        }
        fb_draw_char(g_col, g_row, c);
        g_col++;
        if (g_col >= FB_COLS) {
            fb_newline();
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
}
