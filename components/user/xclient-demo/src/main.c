/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Persistent EL0 xclient demo.  Creates a shared-memory window through
 * xclient, renders directly into the window framebuffer, updates on mouse
 * clicks / keyboard input and stays alive so the xserver desktop keeps the
 * window visible.
 */

#include "libuser.h"
#include "mk.h"
#include "xclient.h"

#define DEMO_W 240
#define DEMO_H 150

typedef struct {
    char ch;
    unsigned char rows[7];
} demo_glyph_t;

static const demo_glyph_t g_font[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},
    {'A', {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'B', {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E}},
    {'C', {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}},
    {'D', {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E}},
    {'E', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}},
    {'F', {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10}},
    {'G', {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0E}},
    {'H', {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}},
    {'I', {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'J', {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C}},
    {'K', {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}},
    {'L', {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F}},
    {'M', {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}},
    {'N', {0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11}},
    {'O', {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'P', {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10}},
    {'Q', {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}},
    {'R', {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11}},
    {'S', {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}},
    {'T', {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04}},
    {'U', {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}},
    {'V', {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04}},
    {'W', {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}},
    {'X', {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11}},
    {'Y', {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}},
    {'Z', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F}},
    {'0', {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}},
    {'1', {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E}},
    {'2', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}},
    {'3', {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E}},
    {'4', {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}},
    {'5', {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E}},
    {'6', {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}},
    {'7', {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08}},
    {'8', {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}},
    {'9', {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C}},
    {':', {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}},
    {'-', {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}},
    {'?', {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}},
    {'.', {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C}},
};

static unsigned int g_fb_w;
static unsigned int g_fb_h;
static unsigned int *g_fb;
static unsigned int g_clicks;
static int g_marker_x = -1;
static int g_marker_y = -1;
static int g_focused = 1;
static char g_last_key = '-';

static void demo_fill(int x, int y, int w, int h, unsigned int color) {
    if (!g_fb || w <= 0 || h <= 0) {
        return;
    }
    int x1 = x + w;
    int y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int)g_fb_w) x1 = (int)g_fb_w;
    if (y1 > (int)g_fb_h) y1 = (int)g_fb_h;
    for (int py = y; py < y1; py++) {
        unsigned int *row = g_fb + (unsigned long)py * g_fb_w;
        for (int px = x; px < x1; px++) {
            row[px] = color;
        }
    }
}

static const demo_glyph_t *demo_glyph(char c) {
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    for (unsigned long i = 0; i < sizeof(g_font) / sizeof(g_font[0]); i++) {
        if (g_font[i].ch == c) {
            return &g_font[i];
        }
    }
    return 0;
}

static void demo_text(int x, int y, const char *text, unsigned int color,
                      int scale) {
    if (!text) {
        return;
    }
    while (*text) {
        const demo_glyph_t *glyph = demo_glyph(*text++);
        if (glyph) {
            for (int row = 0; row < 7; row++) {
                unsigned char bits = glyph->rows[row];
                for (int col = 0; col < 5; col++) {
                    if ((bits & (0x10U >> col)) != 0) {
                        demo_fill(x + col * scale, y + row * scale,
                                  scale, scale, color);
                    }
                }
            }
        }
        x += 6 * scale;
    }
}

static void demo_render(void) {
    if (!g_fb) {
        return;
    }
    /* vertical background gradient */
    for (unsigned int y = 0; y < g_fb_h; y++) {
        unsigned int t = g_fb_h > 1 ? y * 255U / (g_fb_h - 1U) : 0;
        unsigned int r = 24U - (10U * t) / 255U;
        unsigned int g = 41U - (18U * t) / 255U;
        unsigned int b = 74U - (33U * t) / 255U;
        demo_fill(0, (int)y, (int)g_fb_w, 1,
                  0xff000000U | (r << 16) | (g << 8) | b);
    }
    unsigned int accent = g_focused ? 0xff4a7bd0U : 0xff4a5568U;
    demo_fill(0, 0, (int)g_fb_w, 4, accent);
    demo_text(12, 12, "XCLIENT DEMO", 0xfff3f7ffU, 2);
    char dimline[32];
    oa_snprintf(dimline, sizeof(dimline), "%uX%u SHARED FB", g_fb_w, g_fb_h);
    demo_text(12, 34, dimline, 0xff9fb0cdU, 1);

    demo_fill(12, 48, (int)g_fb_w - 24, 66, 0xff142238U);
    demo_fill(12, 48, (int)g_fb_w - 24, 1, accent);
    demo_fill(12, 113, (int)g_fb_w - 24, 1, accent);
    demo_fill(12, 48, 1, 66, accent);
    demo_fill((int)g_fb_w - 13, 48, 1, 66, accent);

    char line[32];
    oa_snprintf(line, sizeof(line), "CLICKS: %d",
                (int)g_clicks);
    demo_text(22, 58, line, 0xffedf3ffU, 1);
    char keyline[16];
    keyline[0] = 'K';
    keyline[1] = 'E';
    keyline[2] = 'Y';
    keyline[3] = ':';
    keyline[4] = ' ';
    keyline[5] = g_last_key;
    keyline[6] = 0;
    demo_text(22, 74, keyline, 0xff9fb0cdU, 1);
    demo_text(22, 92, g_focused ? "FOCUS: ON" : "FOCUS: OFF",
              0xff65d9a7U, 1);

    if (g_marker_x >= 0 && g_marker_y >= 0) {
        unsigned int color = (g_clicks & 1U) ? 0xff65d9a7U : 0xfff39ac6U;
        demo_fill(g_marker_x - 3, g_marker_y - 3, 7, 7, color);
        demo_fill(g_marker_x - 1, g_marker_y - 1, 3, 3, 0xffffffffU);
    }
    demo_text(12, 126, "CLICK / KEY TEST", 0xff5d6b84U, 1);
    demo_fill(168, 124, 24, 8, 0xff2458e6U);
    demo_fill(196, 124, 24, 8, g_focused ? 0xff65d9a7U : 0xff4a5568U);
}

static int demo_present(void) {
    if (!g_fb) {
        return -1;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    /* xclient_window_present is called by the loop with the window id; keep
     * this helper for direct rendering callers. */
    return 0;
}

static void demo_log(const char *text) {
    oa_puts(text);
}

int main(void) {
    xclient_window_t win = 0;
    for (int attempt = 0; attempt < 200 && win == 0; attempt++) {
        if (xclient_connect() == 0) {
            win = xclient_window_create(180, 110, DEMO_W, DEMO_H, "XCLIENT");
        }
        if (win == 0) {
            mk_sleep_ticks(5);
        }
    }
    if (win == 0) {
        demo_log("[xclient-demo] create failed\n");
        return 1;
    }
    g_fb = (unsigned int *)xclient_window_framebuffer(win);
    g_fb_w = xclient_window_width(win);
    g_fb_h = xclient_window_height(win);
    if (!g_fb || g_fb_w == 0 || g_fb_h == 0) {
        demo_log("[xclient-demo] framebuffer failed\n");
        (void)xclient_window_destroy(win);
        return 1;
    }
    char line[64];
    oa_snprintf(line, sizeof(line), "[xclient-demo] window created %ux%u\n",
                g_fb_w, g_fb_h);
    oa_puts(line);
    demo_render();
    (void)demo_present();
    (void)xclient_window_present(win);
    demo_log("[xclient-demo] ready\n");

    for (;;) {
        xclient_event_t ev;
        int dirty = 0;
        int close_requested = 0;
        int rc;
        while ((rc = xclient_poll_event(win, &ev)) > 0) {
            if (ev.type == XCLIENT_EVENT_MOUSE_DOWN) {
                g_clicks++;
                g_marker_x = ev.x;
                g_marker_y = ev.y;
                dirty = 1;
            } else if (ev.type == XCLIENT_EVENT_KEY_DOWN) {
                unsigned int ch = ev.ch ? ev.ch : ev.keycode;
                if (ch >= 32 && ch < 127) {
                    g_last_key = (char)ch;
                } else {
                    g_last_key = '?';
                }
                dirty = 1;
            } else if (ev.type == XCLIENT_EVENT_FOCUS_IN) {
                if (!g_focused) {
                    g_focused = 1;
                    dirty = 1;
                }
            } else if (ev.type == XCLIENT_EVENT_FOCUS_OUT) {
                if (g_focused) {
                    g_focused = 0;
                    dirty = 1;
                }
            } else if (ev.type == XCLIENT_EVENT_RESIZE) {
                g_fb_w = xclient_window_width(win);
                g_fb_h = xclient_window_height(win);
                char msg[64];
                oa_snprintf(msg, sizeof(msg),
                            "[xclient-demo] resize %ux%u\n",
                            g_fb_w, g_fb_h);
                demo_log(msg);
                dirty = 1;
            } else if (ev.type == XCLIENT_EVENT_MAXIMIZE) {
                demo_log("[xclient-demo] maximize\n");
                dirty = 1;
            } else if (ev.type == XCLIENT_EVENT_RESTORE) {
                demo_log("[xclient-demo] restore\n");
                dirty = 1;
            } else if (ev.type == XCLIENT_EVENT_MINIMIZE) {
                demo_log("[xclient-demo] minimize\n");
            } else if (ev.type == XCLIENT_EVENT_CLOSE) {
                demo_log("[xclient-demo] close\n");
                close_requested = 1;
                break;
            }
        }
        if (close_requested) {
            (void)xclient_window_destroy(win);
            demo_log("[xclient-demo] closed\n");
            break;
        }
        if (rc < 0) {
            demo_log("[xclient-demo] event error\n");
            mk_sleep_ticks(50);
            continue;
        }
        if (dirty) {
            demo_render();
            (void)xclient_window_present(win);
        }
        mk_sleep_ticks(10);
    }
    return 0;
}
