/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Lightweight EwokOS desktop application windows opened from the wasm Dock.
 */

#include "desk_apps.h"

#if defined(__wasm__)

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "desk_compat.h"
#include "dui/dui_draw.h"
#include "dui/font.h"
#include "gfx.h"
#include "libuser.h"

#define APP_MAX 12
#define APP_TITLE_H 36
#define APP_MENU_H 30
#define APP_DOCK_GUARD 112
#define APP_TEXT 0xFFF5F7FAU
#define APP_DIM 0xFFA9AFBCU
#define APP_MUTED 0xFF7E8593U
#define APP_ACCENT 0xFF0A84FFU
#define APP_GREEN 0xFF30D158U
#define APP_ORANGE 0xFFFF9F0AU
#define APP_RED 0xFFFF453AU

typedef struct {
    int used;
    char id[24];
    char title[40];
    char icon[24];
    int x;
    int y;
    int w;
    int h;
    int minimized;
    int maximized;
    int norm_x;
    int norm_y;
    int norm_w;
    int norm_h;
    int dragging;
    int drag_dx;
    int drag_dy;
    int z;
    int state[8];
} app_win_t;

static app_win_t g_win[APP_MAX];
static int g_z;
static int g_screen_w = 1280;
static int g_screen_h = 800;
static int g_light;

/* ---- small helpers ------------------------------------------------------- */

static void app_copy(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) {
        return;
    }
    size_t n = 0;
    if (src) {
        while (src[n] && n + 1 < cap) {
            dst[n] = src[n];
            n++;
        }
    }
    dst[n] = 0;
}

static int app_eq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int app_ieq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static void app_zero(void *dst, size_t len) {
    memset(dst, 0, len);
}

static int app_abs(int v) {
    return v < 0 ? -v : v;
}

static int app_contains(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    size_t nl = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && p[i] == needle[i]) i++;
        if (i == nl) return 1;
    }
    return 0;
}

static int app_ends_with(const char *s, const char *suffix) {
    if (!s || !suffix) return 0;
    size_t sl = strlen(s), fl = strlen(suffix);
    if (fl > sl) return 0;
    return app_eq(s + sl - fl, suffix);
}

static dui_font_t *app_font(void) {
    return dui_font_role(DUI_FONT_ROLE_UI);
}

static int app_text_width(int px, const char *s) {
    return dui_text_width(app_font(), px, s);
}

static int app_text_height(int px) {
    return dui_font_height(app_font(), px);
}

static void app_text(gfx_t *g, int px, int x, int y, const char *s,
                     uint32_t color, int cx, int cy, int cw, int ch) {
    int clipped = cw > 0 && ch > 0;
    dui_text_draw_clipped(g, app_font(), px, x, y, s, color,
                          clipped ? true : false, cx, cy, cw, ch);
}

static void app_text_bold(gfx_t *g, int px, int x, int y, const char *s,
                          uint32_t color, int cx, int cy, int cw, int ch) {
    int clipped = cw > 0 && ch > 0;
    dui_text_draw_styled(g, app_font(), px, x, y, s, color, true,
                         clipped ? true : false, cx, cy, cw, ch);
}

static void app_text_center(gfx_t *g, int px, int cx, int y, const char *s,
                            uint32_t color, int clip_x, int clip_y, int clip_w,
                            int clip_h) {
    int w = app_text_width(px, s);
    app_text(g, px, cx - w / 2, y, s, color, clip_x, clip_y, clip_w, clip_h);
}

static void app_text_vcenter(gfx_t *g, int px, int x, int y, int h,
                             const char *s, uint32_t color, int clip_x,
                             int clip_y, int clip_w, int clip_h) {
    int th = app_text_height(px);
    app_text(g, px, x, y + (h - th) / 2, s, color, clip_x, clip_y, clip_w,
             clip_h);
}

static void app_button(gfx_t *g, int x, int y, int w, int h, const char *label,
                       uint32_t bg, uint32_t fg, int clip_x, int clip_y,
                       int clip_w, int clip_h) {
    dui_draw_rrect_fill(g, x, y, w, h, 7, bg);
    dui_draw_rrect_outline(g, x, y, w, h, 7, 1, 0x33FFFFFFU);
    int px = 15;
    int tw = app_text_width(px, label);
    int th = app_text_height(px);
    app_text(g, px, x + (w - tw) / 2, y + (h - th) / 2, label, fg, clip_x,
             clip_y, clip_w, clip_h);
}

static void app_line(gfx_t *g, int x0, int y0, int x1, int y1,
                     uint32_t color) {
    int dx = app_abs(x1 - x0);
    int sx = x0 < x1 ? 1 : -1;
    int dy = -app_abs(y1 - y0);
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (x0 >= 0 && x0 < g->w && y0 >= 0 && y0 < g->h) {
            g->px[(uint32_t)y0 * (uint32_t)g->stride_px + (uint32_t)x0] =
                color | 0xFF000000U;
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static void app_put(gfx_t *g, int x, int y, uint32_t color) {
    if (x < 0 || y < 0 || x >= g->w || y >= g->h) return;
    g->px[(uint32_t)y * (uint32_t)g->stride_px + (uint32_t)x] =
        color | 0xFF000000U;
}

static void app_fill_tri(gfx_t *g, int x0, int y0, int x1, int y1, int x2,
                         int y2, uint32_t color) {
    int minx = x0 < x1 ? x0 : x1;
    if (x2 < minx) minx = x2;
    int maxx = x0 > x1 ? x0 : x1;
    if (x2 > maxx) maxx = x2;
    int miny = y0 < y1 ? y0 : y1;
    if (y2 < miny) miny = y2;
    int maxy = y0 > y1 ? y0 : y1;
    if (y2 > maxy) maxy = y2;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= g->w) maxx = g->w - 1;
    if (maxy >= g->h) maxy = g->h - 1;
    int area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0);
    if (area == 0) return;
    for (int y = miny; y <= maxy; y++) {
        for (int x = minx; x <= maxx; x++) {
            int w0 = (x1 - x) * (y2 - y) - (x2 - x) * (y1 - y);
            int w1 = (x2 - x) * (y0 - y) - (x0 - x) * (y2 - y);
            int w2 = (x0 - x) * (y1 - y) - (x1 - x) * (y0 - y);
            if (area > 0) {
                if (w0 >= 0 && w1 >= 0 && w2 >= 0) app_put(g, x, y, color);
            } else {
                if (w0 <= 0 && w1 <= 0 && w2 <= 0) app_put(g, x, y, color);
            }
        }
    }
}

static void app_fill_quad(gfx_t *g, int x0, int y0, int x1, int y1, int x2,
                          int y2, int x3, int y3, uint32_t color) {
    app_fill_tri(g, x0, y0, x1, y1, x2, y2, color);
    app_fill_tri(g, x0, y0, x2, y2, x3, y3, color);
}

static void app_content_rect(const app_win_t *w, int *x, int *y, int *cw,
                             int *ch) {
    *x = w->x + 1;
    *y = w->y + APP_TITLE_H;
    *cw = w->w - 2;
    *ch = w->h - APP_TITLE_H - 1;
}

static void app_default_size(const char *id, int *out_w, int *out_h) {
    int w = 660, h = 430;
    if (app_eq(id, "finder")) {
        w = 760;
        h = 470;
    } else if (app_eq(id, "terminal")) {
        w = 680;
        h = 420;
    } else if (app_eq(id, "music")) {
        w = 720;
        h = 470;
    } else if (app_eq(id, "video")) {
        w = 720;
        h = 470;
    } else if (app_eq(id, "studio3d")) {
        w = 780;
        h = 500;
    } else if (app_eq(id, "prism")) {
        w = 780;
        h = 500;
    } else if (app_eq(id, "weather")) {
        w = 380;
        h = 420;
    } else if (app_eq(id, "settings")) {
        w = 780;
        h = 520;
    } else if (app_eq(id, "hello")) {
        w = 600;
        h = 400;
    } else if (app_eq(id, "taskmgr")) {
        w = 720;
        h = 460;
    }
    *out_w = w;
    *out_h = h;
}

static int app_win_at(int x, int y) {
    int best = -1;
    int best_z = -1;
    for (int i = 0; i < APP_MAX; i++) {
        app_win_t *w = &g_win[i];
        if (!w->used || w->minimized) continue;
        if (x >= w->x && y >= w->y && x < w->x + w->w &&
            y < w->y + w->h && w->z > best_z) {
            best = i;
            best_z = w->z;
        }
    }
    return best;
}

static void app_bring_front(app_win_t *w) {
    w->z = ++g_z;
    w->minimized = 0;
}

/* ---- Finder -------------------------------------------------------------- */

static void draw_small_folder(gfx_t *g, int x, int y, int size, uint32_t col) {
    dui_draw_rrect_fill(g, x, y + size / 4, size, size * 2 / 3, 3, col);
    dui_draw_rrect_fill(g, x, y + size / 6, size / 2, size / 4, 2, col);
    gfx_fill(g, x + 2, y + size / 2, size - 4, 1, 0x33FFFFFFU);
}

static void draw_finder(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    uint32_t bg = g_light ? 0xFFF6F8FCU : 0xFF1B1E25U;
    uint32_t side = g_light ? 0xFFE9EEF6U : 0xFF15171DU;
    uint32_t fg = g_light ? 0xFF1B2432U : APP_TEXT;
    uint32_t dim = g_light ? 0xFF64748BU : APP_DIM;
    dui_draw_rrect_fill(g, x, y, w, h, 0, bg);
    int sb_w = 190;
    if (sb_w > w / 2) sb_w = w / 2;
    gfx_fill(g, x, y, sb_w, h, side);
    gfx_fill(g, x + sb_w, y, 1, h, g_light ? 0x22000000U : 0x22FFFFFFU);

    static const char *fav[] = {"Desktop", "Documents", "Downloads",
                                "Applications", "iCloud Drive", "Shared"};
    int sel_side = win->state[1] % 6;
    for (int i = 0; i < 6; i++) {
        int ry = y + 16 + i * 34;
        if (ry + 30 > y + h) break;
        if (i == sel_side) {
            dui_draw_rrect_fill(g, x + 8, ry, sb_w - 16, 30, 6,
                                g_light ? 0x220A84FFU : 0x330A84FFU);
        }
        draw_small_folder(g, x + 18, ry + 5, 18,
                          i == 0 ? 0xFF3B9BFFU : 0xFF4F8DF7U);
        app_text_vcenter(g, 15, x + 44, ry, 30, fav[i], fg, x, y, w, h);
    }

    int mx = x + sb_w + 16;
    int mw = w - sb_w - 32;
    app_text(g, 15, mx, y + 12, "Applications  /  /ext2", fg, x, y, w, h);
    gfx_fill(g, mx, y + 40, mw, 1, g_light ? 0x22000000U : 0x22FFFFFFU);

    desk_dirent_t entries[24];
    int n = desk_list_dir("/ext2", entries, 24);
    if (n < 0) n = 0;
    int sel = win->state[0];
    int list_y = y + 48;
    int row_h = 34;
    int max_rows = (h - 48 - 34) / row_h;
    if (max_rows < 1) max_rows = 1;
    if (sel >= n) sel = n > 0 ? n - 1 : 0;
    for (int i = 0; i < n && i < max_rows; i++) {
        int ry = list_y + i * row_h;
        if (i == sel) {
            dui_draw_rrect_fill(g, mx - 4, ry, mw + 8, row_h - 2, 6,
                                g_light ? 0x260A84FFU : 0x330A84FFU);
        }
        uint32_t icol = 0xFF5AC8FAU;
        if (app_ends_with(entries[i].name, ".json")) icol = 0xFFF4BF4FU;
        else if (app_ends_with(entries[i].name, ".jpg")) icol = 0xFF38BDF8U;
        else if (app_ends_with(entries[i].name, ".ttf")) icol = 0xFFC084FCU;
        else if (app_eq(entries[i].name, "sh") ||
                 app_eq(entries[i].name, "desktop"))
            icol = 0xFF34D399U;
        dui_draw_rrect_fill(g, mx + 2, ry + 7, 20, 20, 5, icol);
        gfx_fill(g, mx + 6, ry + 13, 12, 2, 0x66FFFFFFU);
        gfx_fill(g, mx + 6, ry + 18, 8, 2, 0x66FFFFFFU);
        app_text_vcenter(g, 15, mx + 32, ry, row_h - 2, entries[i].name, fg,
                         mx, y, mw, h);
    }
    if (n == 0) {
        app_text(g, 15, mx + 4, list_y + 12, "No files in /ext2", dim, mx, y,
                 mw, h);
    }
    char status[64];
    oa_snprintf(status, sizeof(status), "%d items - /ext2", n);
    app_text(g, 15, mx, y + h - 26, status, dim, mx, y, mw, h);
}

static void click_finder(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int lx = x - cx;
    int ly = y - cy;
    int sb_w = 190;
    if (sb_w > cw / 2) sb_w = cw / 2;
    if (lx < sb_w) {
        int row = (ly - 16) / 34;
        if (row >= 0 && row < 6) w->state[1] = row;
        return;
    }
    int mx = sb_w + 16;
    int row = (ly - 48) / 34;
    if (row >= 0) {
        desk_dirent_t entries[24];
        int n = desk_list_dir("/ext2", entries, 24);
        if (row < n) w->state[0] = row;
    }
    (void)mx;
}

/* ---- Terminal ------------------------------------------------------------ */

static void draw_terminal(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF0A0E13U);
    dui_draw_rrect_fill(g, x, y, w, 32, 0, 0xFF141A22U);
    gfx_fill(g, x, y + 31, w, 1, 0x22FFFFFFU);
    app_text_vcenter(g, 15, x + 16, y, 32, "sh - /bin/sh", APP_DIM, x, y, w, h);
    int lx = x + 16;
    int ly = y + 44;
    int lh = 24;
    static const char *base_lines[] = {
        "OS-Anything wasm32 shell",
        "oa> uname -a",
        "EwokOS wasm32 OS-Anything 0.1.0",
        "oa> ps",
        "PID PPID STATE    NAME",
        "1   0    runnable init",
        "2   1    blocked  desktop",
    };
    int count = (int)(sizeof(base_lines) / sizeof(base_lines[0]));
    int show_more = (win->state[0] & 1) != 0;
    for (int i = 0; i < count; i++) {
        int ty = ly + i * lh;
        if (ty + 20 > y + h) break;
        uint32_t col = (i == 1 || i == 3) ? 0xFF6EE7B7U : 0xFFD7E3F4U;
        app_text(g, 15, lx, ty, base_lines[i], col, x, y, w, h);
    }
    if (show_more) {
        const char *more[] = {"oa> ls /ext2",
                              "desktop  font.ttf  shell.json  sh  starwars.jpg",
                              "oa> echo Hello EwokOS", "Hello EwokOS"};
        for (int i = 0; i < 4; i++) {
            int ty = ly + (count + i) * lh;
            if (ty + 20 > y + h) break;
            app_text(g, 15, lx, ty, more[i],
                     i == 0 || i == 2 ? 0xFF6EE7B7U : 0xFFD7E3F4U, x, y, w, h);
        }
    }
    int prompt_y = ly + (count + (show_more ? 4 : 0)) * lh;
    if (prompt_y + 20 < y + h) {
        app_text(g, 15, lx, prompt_y, "oa>", 0xFF6EE7B7U, x, y, w, h);
        long long ms = oa_clock_ms_for(0);
        if (((ms / 500) & 1) == 0) {
            gfx_fill(g, lx + 34, prompt_y + 4, 8, 15, 0xFFB7C3D6U);
        }
    }
}

/* ---- Music --------------------------------------------------------------- */

static const char *MUSIC_TITLES[3] = {"The Force Theme", "Cantina Band",
                                      "Binary Sunset"};
static const char *MUSIC_ARTISTS[3] = {"EwokOS Ensemble", "Galaxy Jazz Trio",
                                       "Tatooine Strings"};
static const char *MUSIC_ALBUMS[3] = {"Galaxy Sessions", "Mos Eisley Live",
                                      "Dual Sun Recordings"};

static void music_layout(int x, int y, int w, int h, int *ax, int *ay,
                         int *art, int *rx, int *rw) {
    int a = h - 120;
    if (a > 250) a = 250;
    if (a < 96) a = 96;
    *art = a;
    *ax = x + 32;
    *ay = y + 24;
    *rx = *ax + a + 30;
    *rw = x + w - 24 - *rx;
    if (*rw < 160) {
        *art = (w - 110) / 2;
        if (*art > a) *art = a;
        if (*art < 64) *art = 64;
        *rx = *ax + *art + 24;
        *rw = x + w - 20 - *rx;
    }
}

static void draw_music(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF111318U);
    int ax, ay, art, rx, rw;
    music_layout(x, y, w, h, &ax, &ay, &art, &rx, &rw);
    int idx = win->state[1] % 3;
    if (idx < 0) idx += 3;
    int playing = win->state[0] & 1;
    const uint32_t art_top[3] = {0xFFFF6882U, 0xFFFFB347U, 0xFF7C6DF8U};
    const uint32_t art_bot[3] = {0xFF7A1138U, 0xFF8A3B12U, 0xFF2B2288U};
    dui_draw_shadow(g, ax, ay, art, art, 16, 20, 8, 0x66000000U);
    dui_draw_gradient(g, ax, ay, art, art, 16, art_top[idx], art_bot[idx], 0);
    dui_draw_rrect_outline(g, ax, ay, art, art, 16, 1, 0x44FFFFFFU);
    int acx = ax + art / 2;
    int acy = ay + art / 2;
    static const int bar_h[5] = {26, 52, 74, 42, 30};
    for (int i = 0; i < 5; i++) {
        int bh = bar_h[i] * art / 120;
        if (bh < 8) bh = 8;
        int bx = acx - art / 4 + i * art / 12;
        dui_draw_rrect_fill(g, bx, acy - bh / 2, art / 24 + 2, bh, 4,
                            0xEEFFFFFFU);
    }
    app_text_bold(g, 28, rx, y + 20, MUSIC_TITLES[idx], APP_TEXT, x, y, w, h);
    app_text(g, 18, rx, y + 62, MUSIC_ARTISTS[idx], APP_DIM, x, y, w, h);
    app_text(g, 15, rx, y + 92, MUSIC_ALBUMS[idx], APP_MUTED, x, y, w, h);

    long long now = oa_clock_ms_for(0);
    int prog = 42;
    if (playing) {
        long long secs = now / 1000LL;
        if (secs < 0) secs = 0;
        prog = (int)((secs % 180LL) * 100LL / 180LL);
    } else {
        prog = win->state[2] % 101;
    }
    int bar_y = y + 142;
    int bar_w = rw;
    if (bar_w < 80) bar_w = 80;
    dui_draw_rrect_fill(g, rx, bar_y, bar_w, 6, 6, 0x33FFFFFFU);
    dui_draw_rrect_fill(g, rx, bar_y, bar_w * prog / 100, 6, 6, APP_TEXT);
    dui_draw_circle_fill(g, rx + bar_w * prog / 100, bar_y + 3, 5, APP_TEXT);
    char t1[16], t2[16];
    int total_s = 180 + idx * 24;
    int cur_s = total_s * prog / 100;
    oa_snprintf(t1, sizeof(t1), "%d:%02d", cur_s / 60, cur_s % 60);
    oa_snprintf(t2, sizeof(t2), "%d:%02d", total_s / 60, total_s % 60);
    app_text(g, 13, rx, bar_y + 12, t1, APP_MUTED, x, y, w, h);
    int tw2 = app_text_width(13, t2);
    app_text(g, 13, rx + bar_w - tw2, bar_y + 12, t2, APP_MUTED, x, y, w, h);

    int ccy = y + 235;
    if (ccy + 34 > y + h) ccy = y + h - 78;
    int pcx = rx + rw / 2;
    dui_draw_circle_fill(g, pcx - 64, ccy, 18, 0x22FFFFFFU);
    dui_draw_circle_fill(g, pcx + 64, ccy, 18, 0x22FFFFFFU);
    dui_draw_circle_fill(g, pcx, ccy, 24, APP_ACCENT);
    if (playing) {
        gfx_fill(g, pcx - 8, ccy - 10, 6, 20, 0xFFFFFFFFU);
        gfx_fill(g, pcx + 2, ccy - 10, 6, 20, 0xFFFFFFFFU);
    } else {
        app_fill_tri(g, pcx - 6, ccy - 10, pcx - 6, ccy + 10, pcx + 10, ccy,
                     0xFFFFFFFFU);
    }
    app_fill_tri(g, pcx - 56, ccy - 7, pcx - 56, ccy + 7, pcx - 70, ccy,
                 0xFFD7E3F4U);
    app_fill_tri(g, pcx + 56, ccy - 7, pcx + 56, ccy + 7, pcx + 70, ccy,
                 0xFFD7E3F4U);
    app_text(g, 13, rx, y + h - 28, "EwokOS Music - WebAssembly Audio Demo",
             APP_MUTED, x, y, w, h);
}

static void click_music(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int ax, ay, art, rx, rw;
    music_layout(cx, cy, cw, ch, &ax, &ay, &art, &rx, &rw);
    int ccy = cy + 235;
    if (ccy + 34 > cy + ch) ccy = cy + ch - 78;
    int pcx = rx + rw / 2;
    if (y >= ccy - 28 && y <= ccy + 28) {
        if (x >= pcx - 28 && x <= pcx + 28) {
            if (w->state[0] & 1) {
                long long secs = oa_clock_ms_for(0) / 1000LL;
                if (secs < 0) secs = 0;
                w->state[2] = (int)((secs % 180LL) * 100LL / 180LL);
            }
            w->state[0] ^= 1;
            return;
        }
        if (x >= pcx - 86 && x <= pcx - 40) {
            w->state[1] = (w->state[1] + 2) % 3;
            w->state[2] = 0;
            return;
        }
        if (x >= pcx + 40 && x <= pcx + 86) {
            w->state[1] = (w->state[1] + 1) % 3;
            w->state[2] = 0;
            return;
        }
    }
    int bar_y = cy + 142;
    if (x >= rx && x <= rx + rw && y >= bar_y - 8 && y <= bar_y + 20) {
        int pct = (x - rx) * 100 / (rw > 0 ? rw : 1);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        w->state[2] = pct;
        if (w->state[0] & 1) w->state[0] = 0;
    }
}

/* ---- Video --------------------------------------------------------------- */

static void draw_video(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF0D1017U);
    int playing = win->state[0] & 1;
    int vx = x + 20;
    int vy = y + 18;
    int vw = w - 40;
    int vh = h - 96;
    if (vh < 120) vh = h - 60;
    dui_draw_rrect_fill(g, vx, vy, vw, vh, 12, 0xFF05070CU);
    dui_draw_gradient(g, vx, vy, vw, vh, 12, 0xFF1B2E52U, 0xFF0A0F1CU, 0);
    for (int i = 0; i < 40; i++) {
        int sx = vx + 12 + (i * 97) % (vw > 20 ? vw - 24 : 1);
        int sy = vy + 10 + (i * 53) % (vh > 20 ? vh - 20 : 1);
        gfx_fill(g, sx, sy, 2, 2, 0x88DCEBFFU);
    }
    int ccx = vx + vw / 2;
    int ccy = vy + vh / 2;
    dui_draw_circle_fill(g, ccx, ccy, 34, 0x55000000U);
    dui_draw_circle_fill(g, ccx, ccy, 30, 0xCCFFFFFFU);
    if (playing) {
        gfx_fill(g, ccx - 8, ccy - 12, 6, 24, 0xFF0B1526U);
        gfx_fill(g, ccx + 2, ccy - 12, 6, 24, 0xFF0B1526U);
    } else {
        app_fill_tri(g, ccx - 8, ccy - 12, ccx - 8, ccy + 12, ccx + 13, ccy,
                     0xFF0B1526U);
    }
    int prog = win->state[1] % 101;
    if (playing) {
        long long secs = oa_clock_ms_for(0) / 1000LL;
        if (secs < 0) secs = 0;
        prog = (int)((secs % 120LL) * 100LL / 120LL);
    }
    int tx = x + 24;
    int ty = vy + vh + 14;
    app_text_bold(g, 17, tx, ty, "EwokOS Desktop Tour", APP_TEXT, x, y, w, h);
    app_text(g, 14, tx, ty + 24,
             playing ? "Now Playing - 1280x800 - wasm32" : "Paused - Click to play",
             APP_DIM, x, y, w, h);
    int bar_y = y + h - 32;
    int bar_w = w - 48;
    dui_draw_rrect_fill(g, x + 24, bar_y, bar_w, 5, 3, 0x33FFFFFFU);
    dui_draw_rrect_fill(g, x + 24, bar_y, bar_w * prog / 100, 5, 3, APP_ACCENT);
    dui_draw_circle_fill(g, x + 24 + bar_w * prog / 100, bar_y + 2, 6, APP_TEXT);
}

static void click_video(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int vx = cx + 20, vy = cy + 18, vw = cw - 40, vh = ch - 96;
    if (vh < 120) vh = ch - 60;
    int ccx = vx + vw / 2;
    int ccy = vy + vh / 2;
    int dx = x - ccx, dy = y - ccy;
    if (dx * dx + dy * dy <= 36 * 36) {
        w->state[0] ^= 1;
        return;
    }
    int bar_y = cy + ch - 32;
    if (y >= bar_y - 10 && y <= bar_y + 16 && x >= cx + 20 &&
        x <= cx + cw - 20) {
        int pct = (x - (cx + 24)) * 100 / ((cw - 48) > 0 ? (cw - 48) : 1);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        w->state[1] = pct;
        if (w->state[0] & 1) w->state[0] = 0;
    }
}

/* ---- Studio 3D ----------------------------------------------------------- */

static const char *STUDIO_SCENES[4] = {"Torus", "Cube", "Crystal", "Galaxy"};

static void draw_studio3d(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF0D1018U);
    int sel = win->state[0] % 4;
    if (sel < 0) sel += 4;
    dui_draw_rrect_fill(g, x, y, w, 38, 0, 0xFF161B25U);
    for (int i = 0; i < 4; i++) {
        int tx = x + 16 + i * 92;
        int active = i == sel;
        if (active) {
            dui_draw_rrect_fill(g, tx - 6, y + 5, 78, 28, 7, 0x330A84FFU);
        }
        app_text_vcenter(g, 15, tx, y, 38, STUDIO_SCENES[i],
                         active ? APP_TEXT : APP_DIM, x, y, w, h);
    }
    int ins_w = 184;
    int vx = x;
    int vy = y + 38;
    int vw = w - ins_w;
    int vh = h - 38;
    dui_draw_gradient(g, vx, vy, vw, vh, 0, 0xFF182238U, 0xFF0B0F18U, 0);
    for (int i = 0; i <= 10; i++) {
        int gy = vy + vh * 45 / 100 + i * vh * 5 / 100;
        app_line(g, vx, gy, vx + vw, gy, 0x22FFFFFFU);
    }
    for (int i = 0; i <= 8; i++) {
        int gx = vx + vw / 2 + (i - 4) * 36;
        app_line(g, gx, vy + vh * 40 / 100, vx + vw / 2 + (i - 4) * 82,
                 vy + vh, 0x1FFFFFFFU);
    }
    int cx = vx + vw / 2;
    int cy = vy + vh * 48 / 100;
    if (sel == 0) {
        for (int r = 68; r >= 22; r -= 12) {
            dui_draw_circle_fill(g, cx, cy, r, 0xFF5AC8FAU);
            dui_draw_circle_fill(g, cx, cy, r - 7, 0xFF182238U);
        }
    } else if (sel == 1) {
        int s = 62;
        app_fill_quad(g, cx, cy - s, cx + s, cy - s / 2, cx, cy, cx - s,
                      cy - s / 2, 0xFF93C5FDU);
        app_fill_quad(g, cx - s, cy - s / 2, cx, cy, cx, cy + s, cx - s,
                      cy + s / 2, 0xFF3B82F6U);
        app_fill_quad(g, cx, cy, cx + s, cy - s / 2, cx + s, cy + s / 2, cx,
                      cy + s, 0xFF1D4ED8U);
    } else if (sel == 2) {
        app_fill_tri(g, cx, cy - 86, cx + 58, cy + 58, cx - 58, cy + 58,
                     0xFF7C6DF8U);
        app_fill_tri(g, cx, cy - 86, cx + 58, cy + 58, cx, cy + 14,
                     0xFF38BDF8U);
        app_fill_tri(g, cx, cy - 86, cx - 58, cy + 58, cx, cy + 14,
                     0xFFA5B4FCU);
    } else {
        for (int i = 0; i < 46; i++) {
            int sx = cx - 140 + (i * 73) % 280;
            int sy = cy - 90 + (i * 41) % 180;
            int sz = (i % 5) == 0 ? 3 : 2;
            gfx_fill(g, sx, sy, sz, sz,
                     i % 3 == 0 ? 0xFFFFD426U : 0xFFE0F2FEU);
        }
        dui_draw_circle_fill(g, cx, cy, 44, 0x667C6DF8U);
        dui_draw_circle_fill(g, cx, cy, 24, 0xCC38BDF8U);
    }
    gfx_fill(g, vx + vw, vy, 1, vh, 0x22FFFFFFU);
    dui_draw_rrect_fill(g, vx + vw, vy, ins_w, vh, 0, 0xFF141822U);
    app_text_bold(g, 16, vx + vw + 14, vy + 14, "Inspector", APP_TEXT, x, y,
                  w, h);
    app_text(g, 14, vx + vw + 14, vy + 48, "Scene", APP_MUTED, x, y, w, h);
    app_text(g, 15, vx + vw + 14, vy + 68, STUDIO_SCENES[sel], APP_TEXT, x, y,
             w, h);
    app_text(g, 14, vx + vw + 14, vy + 106, "Shading", APP_MUTED, x, y, w, h);
    app_text(g, 15, vx + vw + 14, vy + 126, win->state[1] ? "Matcap" : "Studio",
             APP_TEXT, x, y, w, h);
    app_text(g, 14, vx + vw + 14, vy + 164, "Auto Rotate",
             APP_MUTED, x, y, w, h);
    app_text(g, 15, vx + vw + 14, vy + 184, "On", APP_GREEN, x, y, w, h);
    app_text(g, 14, vx + vw + 14, vy + 222, "Triangles", APP_MUTED, x, y, w, h);
    app_text(g, 15, vx + vw + 14, vy + 242, "12,480", APP_TEXT, x, y, w, h);
}

static void click_studio3d(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    if (y < cy + 38) {
        int idx = (x - (cx + 16)) / 92;
        if (idx >= 0 && idx < 4) w->state[0] = idx;
        return;
    }
    int ins_x = cx + cw - 184;
    if (x >= ins_x && y >= cy + 38 + 100 && y <= cy + 38 + 140) {
        w->state[1] ^= 1;
    }
}

/* ---- Prism --------------------------------------------------------------- */

static const uint32_t PRISM_TINTS[5] = {0xFFFFB74DU, 0xFF7DD3FCU, 0xFFF472B6U,
                                        0xFF86EFACU, 0xFFC4B5FDU};
static const char *PRISM_STYLES[3] = {"Blur", "Acrylic", "None"};

static void draw_prism(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF0B1020U);
    dui_draw_rrect_fill(g, x, y, w, 40, 0, 0xFF111A2FU);
    app_text_vcenter(g, 16, x + 16, y, 40, "Prism - Spatial Compositor Studio",
                     APP_TEXT, x, y, w, h);
    int side_w = 190;
    int deck_h = 76;
    int sx = x;
    int sy = y + 40;
    int sh = h - 40;
    dui_draw_rrect_fill(g, sx, sy, side_w, sh, 0, 0xFF0E1528U);
    app_text(g, 14, sx + 14, sy + 12, "Glass Tints", APP_MUTED, x, y, w, h);
    int sel_tint = win->state[1] % 5;
    if (sel_tint < 0) sel_tint += 5;
    for (int i = 0; i < 5; i++) {
        int ry = sy + 40 + i * 38;
        if (i == sel_tint) {
            dui_draw_rrect_fill(g, sx + 8, ry, side_w - 16, 32, 7,
                                0x22FFFFFFU);
        }
        dui_draw_circle_fill(g, sx + 26, ry + 16, 9, PRISM_TINTS[i]);
        char label[24];
        oa_snprintf(label, sizeof(label), "Tint %d", i + 1);
        app_text_vcenter(g, 15, sx + 44, ry, 32, label, APP_TEXT, x, y, w, h);
    }
    int stw = 210;
    dui_draw_rrect_fill(g, sx + side_w, sy, stw, sh - deck_h, 0, 0xFF101B33U);
    app_text(g, 14, sx + side_w + 14, sy + 12, "Mirror Preview", APP_MUTED, x,
             y, w, h);
    int mx = sx + side_w + 16;
    int my = sy + 44;
    int mw = stw - 32;
    int mh = 118;
    if (my + mh > sy + sh - deck_h - 10) mh = sy + sh - deck_h - 10 - my;
    if (mh < 50) mh = 50;
    dui_draw_gradient(g, mx, my, mw, mh, 10, 0xFF1E3A8AU, 0xFF0F172AU, 0);
    dui_draw_rrect_outline(g, mx, my, mw, mh, 10, 1, 0x44FFFFFFU);
    dui_draw_rrect_fill(g, mx + 12, my + 16, mw - 24, mh - 32, 8, 0x44FFFFFFU);
    int px = sx + side_w + stw;
    int pw = x + w - px;
    int ph = h - 40 - deck_h;
    dui_draw_rrect_fill(g, px, sy, pw, ph, 0, 0xFF0A1224U);
    int style = win->state[0] % 3;
    int fx = px + 24;
    int fy = sy + 24;
    int fw = pw - 48;
    int fh = ph - 48;
    if (fw < 80) fw = 80;
    if (fh < 80) fh = 80;
    dui_draw_gradient(g, fx, fy, fw, fh, 14, 0xFF172554U, 0xFF312E81U, 0);
    dui_draw_rrect_fill(g, fx + fw / 5, fy + fh / 5, fw * 3 / 5, fh * 3 / 5,
                        16, 0x66FFFFFFU);
    if (style == 0) {
        dui_draw_rrect_fill(g, fx + fw / 5 + 6, fy + fh / 5 + 6, fw * 3 / 5 - 12,
                            fh * 3 / 5 - 12, 12, 0x66A5B4FCU);
    } else if (style == 1) {
        dui_draw_rrect_fill(g, fx + fw / 5 + 6, fy + fh / 5 + 6, fw * 3 / 5 - 12,
                            fh * 3 / 5 - 12, 12, PRISM_TINTS[sel_tint] & 0x88FFFFFFU);
        dui_draw_rrect_outline(g, fx + fw / 5 + 6, fy + fh / 5 + 6,
                               fw * 3 / 5 - 12, fh * 3 / 5 - 12, 12, 1,
                               0x66FFFFFFU);
    }
    app_text_center(g, 15, fx + fw / 2, fy + fh / 2 - 8,
                    "Prism Stage - Live Backdrop", 0xEEFFFFFFU, px, sy, pw, ph);
    int dy = y + h - deck_h;
    dui_draw_rrect_fill(g, x, dy, w, deck_h, 0, 0xFF0E162AU);
    gfx_fill(g, x, dy, w, 1, 0x22FFFFFFU);
    for (int i = 0; i < 3; i++) {
        int bx = x + 20 + i * 118;
        int active = i == style;
        app_button(g, bx, dy + 23, 102, 30, PRISM_STYLES[i],
                   active ? APP_ACCENT : 0x22FFFFFFU, APP_TEXT, x, dy, w,
                   deck_h);
    }
    app_text(g, 14, x + w - 250, dy + 30,
             "120fps - Subsurface + Glass", APP_MUTED, x, dy, w, deck_h);
}

static void click_prism(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int side_w = 190;
    int deck_h = 76;
    if (x < cx + side_w && y >= cy + 40 + 36 && y < cy + ch - deck_h) {
        int row = (y - (cy + 40 + 40)) / 38;
        if (row >= 0 && row < 5) w->state[1] = row;
        return;
    }
    int dy = cy + ch - deck_h;
    if (y >= dy + 18 && y <= dy + 60) {
        int idx = (x - (cx + 20)) / 118;
        if (idx >= 0 && idx < 3 && x >= cx + 20 + idx * 118 &&
            x <= cx + 20 + idx * 118 + 102) {
            w->state[0] = idx;
        }
    }
}

/* ---- Weather ------------------------------------------------------------- */

static void draw_weather(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    static const char *cities[4] = {"Cupertino", "London", "Tokyo", "Reykjavik"};
    static const char *conds[4] = {"Sunny", "Rain", "Snow", "Clear Night"};
    static const int temps[4] = {21, 14, 3, 12};
    static const int highs[4] = {24, 16, 5, 14};
    static const int lows[4] = {15, 9, -1, 8};
    static const uint32_t tops[4] = {0xFF38BDF8U, 0xFF334155U, 0xFF7DD3FCU,
                                     0xFF0F172AU};
    static const uint32_t bots[4] = {0xFF1D4ED8U, 0xFF1E293BU, 0xFF93C5FDU,
                                     0xFF312E81U};
    int st = win->state[0] % 4;
    if (st < 0) st += 4;
    dui_draw_gradient(g, x, y, w, h, 0, tops[st], bots[st], 0);
    if (st == 0) {
        dui_draw_circle_fill(g, x + w - 78, y + 76, 34, 0x55FFF7C2U);
        dui_draw_circle_fill(g, x + w - 78, y + 76, 24, 0xFFFFE066U);
    } else if (st == 3) {
        dui_draw_circle_fill(g, x + w - 78, y + 76, 24, 0xFFE2E8F0U);
        dui_draw_circle_fill(g, x + w - 68, y + 68, 20, bots[st]);
        for (int i = 0; i < 24; i++) {
            int sx = x + 20 + (i * 61) % (w - 40);
            int sy = y + 16 + (i * 37) % (h / 2);
            gfx_fill(g, sx, sy, 2, 2, 0xAADDEAFFU);
        }
    } else {
        int ccx = x + w - 78;
        int ccy = y + 74;
        dui_draw_circle_fill(g, ccx - 12, ccy + 4, 20, 0xEEF8FAFCU);
        dui_draw_circle_fill(g, ccx + 12, ccy + 2, 24, 0xEEF8FAFCU);
        dui_draw_circle_fill(g, ccx, ccy - 8, 24, 0xEEF8FAFCU);
        if (st == 1) {
            for (int i = 0; i < 18; i++) {
                int rx = x + 20 + (i * 43) % (w - 40);
                int ry = y + 110 + (i * 67) % (h - 190);
                gfx_fill(g, rx, ry, 1, 8, 0x99BFDBFEU);
            }
        } else {
            for (int i = 0; i < 26; i++) {
                int sx = x + 20 + (i * 59) % (w - 40);
                int sy = y + 110 + (i * 61) % (h - 190);
                dui_draw_circle_fill(g, sx, sy, 2, 0xCCFFFFFFU);
            }
        }
    }
    app_text_center(g, 21, x + w / 2, y + 18, cities[st], 0xF2FFFFFFU, x, y,
                    w, h);
    char temp[16];
    oa_snprintf(temp, sizeof(temp), "%d\xC2\xB0", temps[st]);
    app_text_center(g, 68, x + w / 2, y + h / 2 - 78, temp, 0xFFFFFFFFU, x, y,
                    w, h);
    app_text_center(g, 17, x + w / 2, y + h / 2 + 10, conds[st], 0xEEFFFFFFU,
                    x, y, w, h);
    char hl[48];
    oa_snprintf(hl, sizeof(hl), "H:%d\xC2\xB0  L:%d\xC2\xB0", highs[st],
                lows[st]);
    app_text_center(g, 15, x + w / 2, y + h / 2 + 40, hl, 0xCCFFFFFFU, x, y,
                    w, h);
    const char *hint = "Click to cycle weather";
    int hw = app_text_width(13, hint) + 24;
    dui_draw_rrect_fill(g, x + (w - hw) / 2, y + h - 48, hw, 26, 13,
                        0x33000000U);
    app_text_center(g, 13, x + w / 2, y + h - 42, hint, 0xEEFFFFFFU, x, y, w,
                    h);
}

/* ---- Settings ------------------------------------------------------------ */

static const char *SETTINGS_SECTIONS[6] = {
    "Appearance", "Display", "Sound", "Wi-Fi", "Bluetooth", "About"};

static void draw_toggle(gfx_t *g, int x, int y, int on, int clip_x, int clip_y,
                        int clip_w, int clip_h) {
    uint32_t bg = on ? APP_GREEN : 0x44FFFFFFU;
    dui_draw_rrect_fill(g, x, y, 44, 24, 12, bg);
    int kx = on ? x + 32 : x + 12;
    dui_draw_circle_fill(g, kx, y + 12, 9, 0xFFFFFFFFU);
    (void)clip_x;
    (void)clip_y;
    (void)clip_w;
    (void)clip_h;
}

static void draw_slider(gfx_t *g, int x, int y, int w, int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    dui_draw_rrect_fill(g, x, y, w, 8, 4, 0x33FFFFFFU);
    dui_draw_rrect_fill(g, x, y, w * pct / 100, 8, 4, APP_ACCENT);
    dui_draw_circle_fill(g, x + w * pct / 100, y + 4, 8, 0xFFFFFFFFU);
}

static void draw_settings(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    uint32_t bg = g_light ? 0xFFF6F8FCU : 0xFF1A1D24U;
    uint32_t side = g_light ? 0xFFE9EEF6U : 0xFF14171DU;
    uint32_t fg = g_light ? 0xFF1B2432U : APP_TEXT;
    uint32_t dim = g_light ? 0xFF64748BU : APP_DIM;
    dui_draw_rrect_fill(g, x, y, w, h, 0, bg);
    int sb_w = 204;
    if (sb_w > w / 2) sb_w = w / 2;
    gfx_fill(g, x, y, sb_w, h, side);
    gfx_fill(g, x + sb_w, y, 1, h, g_light ? 0x22000000U : 0x22FFFFFFU);
    int sel = win->state[0] % 6;
    if (sel < 0) sel += 6;
    for (int i = 0; i < 6; i++) {
        int ry = y + 20 + i * 42;
        if (ry + 36 > y + h) break;
        if (i == sel) {
            dui_draw_rrect_fill(g, x + 8, ry, sb_w - 16, 36, 8, APP_ACCENT);
        }
        uint32_t icol = i == 0   ? 0xFF7C6DF8U
                        : i == 1 ? 0xFF38BDF8U
                        : i == 2 ? 0xFFFF6882U
                        : i == 3 ? 0xFF34D399U
                        : i == 4 ? 0xFF60A5FAU
                                 : 0xFF94A3B8U;
        dui_draw_circle_fill(g, x + 28, ry + 18, 6, icol);
        app_text_vcenter(g, 15, x + 46, ry, 36, SETTINGS_SECTIONS[i],
                         i == sel ? 0xFFFFFFFFU : fg, x, y, w, h);
    }
    int px = x + sb_w + 26;
    int pw = w - sb_w - 52;
    int py = y + 22;
    app_text_bold(g, 20, px, py, SETTINGS_SECTIONS[sel], fg, x, y, w, h);
    gfx_fill(g, px, py + 34, pw, 1, g_light ? 0x22000000U : 0x22FFFFFFU);
    int ry = py + 50;
    if (sel == 0) {
        app_text(g, 14, px, ry, "Appearance", dim, x, y, w, h);
        static const char *themes[2] = {"Light", "Dark"};
        int th = (g_light ? 0 : 1);
        for (int i = 0; i < 2; i++) {
            int bx = px + i * 150;
            int active = i == th;
            dui_draw_rrect_fill(g, bx, ry + 28, 132, 76, 10,
                                i == 0 ? 0xFFF1F5F9U : 0xFF111827U);
            dui_draw_rrect_outline(g, bx, ry + 28, 132, 76, 10,
                                   active ? 2 : 1,
                                   active ? APP_ACCENT : 0x33FFFFFFU);
            app_text_center(g, 14, bx + 66, ry + 82, themes[i],
                            i == 0 ? 0xFF1B2432U : APP_TEXT, x, y, w, h);
        }
        app_text(g, 14, px, ry + 132, "Accent Color", dim, x, y, w, h);
        int acc = win->state[1] % 5;
        for (int i = 0; i < 5; i++) {
            int bx = px + 140 + i * 38;
            dui_draw_circle_fill(g, bx, ry + 148, 13, PRISM_TINTS[i]);
            if (i == acc) {
                dui_draw_circle_fill(g, bx, ry + 148, 16, 0xFFFFFFFFU);
                dui_draw_circle_fill(g, bx, ry + 148, 13, PRISM_TINTS[i]);
            }
        }
    } else if (sel == 1) {
        app_text(g, 14, px, ry, "Resolution", dim, x, y, w, h);
        app_text_bold(g, 16, px + 150, ry - 2, "1280 x 800", fg, x, y, w, h);
        app_text(g, 14, px, ry + 44, "Brightness", dim, x, y, w, h);
        draw_slider(g, px, ry + 76, pw - 20, win->state[2] ? win->state[2] : 80);
        app_text(g, 14, px, ry + 114, "Color Profile", dim, x, y, w, h);
        app_text(g, 15, px + 150, ry + 112, "Display P3 - sRGB", fg, x, y, w, h);
    } else if (sel == 2) {
        app_text(g, 14, px, ry, "Output Volume", dim, x, y, w, h);
        draw_slider(g, px, ry + 34, pw - 20, win->state[3] ? win->state[3] : 72);
        app_text(g, 14, px, ry + 76, "Output Device", dim, x, y, w, h);
        app_text(g, 15, px + 160, ry + 74, "WebAssembly Audio", fg, x, y, w, h);
    } else if (sel == 3) {
        app_text(g, 15, px, ry, "Wi-Fi", fg, x, y, w, h);
        app_text(g, 14, px, ry + 24,
                 (win->state[4] & 1) ? "EwokNet-5G - Connected" : "Off", dim, x,
                 y, w, h);
        draw_toggle(g, px + pw - 54, ry - 4, win->state[4] & 1, x, y, w, h);
    } else if (sel == 4) {
        app_text(g, 15, px, ry, "Bluetooth", fg, x, y, w, h);
        app_text(g, 14, px, ry + 24, (win->state[5] & 1) ? "On" : "Off", dim, x,
                 y, w, h);
        draw_toggle(g, px + pw - 54, ry - 4, win->state[5] & 1, x, y, w, h);
    } else {
        static const char *labels[5] = {"Operating System", "Architecture",
                                        "Display", "Kernel", "Font"};
        char font_name[32];
        app_copy(font_name, sizeof(font_name), dui_font_name(app_font()));
        const char *vals[5] = {"EwokOS Desktop 1.3", "WebAssembly / wasm32",
                               "1280 x 800", "kernel-posix + musl 1.2.5",
                               font_name};
        for (int i = 0; i < 5; i++) {
            int ly = ry + i * 44;
            app_text(g, 14, px, ly, labels[i], dim, x, y, w, h);
            app_text(g, 15, px + 170, ly - 1, vals[i], fg, x, y, w, h);
            if (i != 4) {
                gfx_fill(g, px, ly + 32, pw, 1,
                         g_light ? 0x14000000U : 0x18FFFFFFU);
            }
        }
    }
}

static void click_settings(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int sb_w = 204;
    if (sb_w > cw / 2) sb_w = cw / 2;
    if (x < cx + sb_w) {
        int row = (y - (cy + 20)) / 42;
        if (row >= 0 && row < 6) w->state[0] = row;
        return;
    }
    int sel = w->state[0] % 6;
    int px = cx + sb_w + 26;
    int pw = cw - sb_w - 52;
    int py = cy + 22;
    int ry = py + 50;
    if (sel == 0) {
        for (int i = 0; i < 5; i++) {
            int bx = px + 140 + i * 38;
            int dx = x - bx, dy = y - (ry + 148);
            if (dx * dx + dy * dy <= 16 * 16) {
                w->state[1] = i;
                return;
            }
        }
    } else if (sel == 1) {
        if (y >= ry + 64 && y <= ry + 96 && x >= px && x <= px + pw - 20) {
            int pct = (x - px) * 100 / ((pw - 20) > 0 ? (pw - 20) : 1);
            if (pct < 5) pct = 5;
            if (pct > 100) pct = 100;
            w->state[2] = pct;
        }
    } else if (sel == 2) {
        if (y >= ry + 22 && y <= ry + 54 && x >= px && x <= px + pw - 20) {
            int pct = (x - px) * 100 / ((pw - 20) > 0 ? (pw - 20) : 1);
            if (pct < 5) pct = 5;
            if (pct > 100) pct = 100;
            w->state[3] = pct;
        }
    } else if (sel == 3) {
        if (y >= ry - 10 && y <= ry + 40 && x >= px + pw - 70 &&
            x <= px + pw) {
            w->state[4] ^= 1;
        }
    } else if (sel == 4) {
        if (y >= ry - 10 && y <= ry + 40 && x >= px + pw - 70 &&
            x <= px + pw) {
            w->state[5] ^= 1;
        }
    }
}

/* ---- Hello --------------------------------------------------------------- */

static void draw_hello(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_gradient(g, x, y, w, h, 0, 0xFF17213AU, 0xFF0B1020U, 0);
    int cx = x + w / 2;
    static const char *greets[3] = {"Hello, EwokOS!", "Welcome to EwokOS Desktop!",
                                    "Thanks for saying hello!"};
    int st = win->state[0] % 3;
    if (st < 0) st += 3;
    for (int i = 0; i < 28; i++) {
        int sx = x + 20 + (i * 97) % (w - 40);
        int sy = y + 16 + (i * 53) % (h / 2);
        gfx_fill(g, sx, sy, 2, 2, 0x55DCEBFFU);
    }
    dui_draw_circle_fill(g, cx, y + 92, 34, 0x337C6DF8U);
    dui_draw_circle_fill(g, cx, y + 92, 24, 0xFF7C6DF8U);
    app_text_center(g, 30, cx, y + 142, greets[st], 0xFFFFFFFFU, x, y, w, h);
    app_text_center(g, 15, cx, y + 188,
                    "A tiny desktop running in WebAssembly", 0xFFB8C4D9U, x, y,
                    w, h);
    int iw = w - 140;
    if (iw > 420) iw = 420;
    if (iw < 160) iw = 160;
    int ix = cx - iw / 2;
    int iy = y + 224;
    dui_draw_rrect_fill(g, ix, iy, iw, 34, 9, 0x22FFFFFFU);
    dui_draw_rrect_outline(g, ix, iy, iw, 34, 9, 1, 0x33FFFFFFU);
    app_text_vcenter(g, 14, ix + 12, iy, 34, "Type a message...", 0xFF8FA0BBU,
                     x, y, w, h);
    int bw = 116;
    int bx = cx - bw - 8;
    int by = iy + 48;
    app_button(g, bx, by, bw, 32, "Say Hello", APP_ACCENT, 0xFFFFFFFFU, x, y,
               w, h);
    app_button(g, bx + bw + 16, by, bw, 32, "Reset", 0x22FFFFFFU, APP_TEXT, x,
               y, w, h);
}

static void click_hello(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int iw = cw - 140;
    if (iw > 420) iw = 420;
    if (iw < 160) iw = 160;
    int bx = cx + cw / 2 - 116 - 8;
    int by = cy + 224 + 48;
    if (y >= by && y <= by + 36) {
        if (x >= bx && x <= bx + 116) {
            w->state[0] = (w->state[0] + 1) % 3;
            return;
        }
        if (x >= bx + 132 && x <= bx + 248) {
            w->state[0] = 0;
        }
    }
}

/* ---- Task Manager -------------------------------------------------------- */

static void draw_taskmgr(gfx_t *g, app_win_t *win, int x, int y, int w, int h) {
    dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF14171EU);
    app_text_bold(g, 18, x + 18, y + 14, "Task Manager", APP_TEXT, x, y, w, h);
    app_text(g, 14, x + 18, y + 42, "Live processes from kernel process table",
             APP_MUTED, x, y, w, h);
    static const char *cards[3] = {"CPU", "Memory", "Processes"};
    static const char *vals[3] = {"12%", "248 MB", "2"};
    for (int i = 0; i < 3; i++) {
        int cw = (w - 48) / 3;
        int cx = x + 18 + i * (cw + 6);
        dui_draw_rrect_fill(g, cx, y + 72, cw, 58, 10, 0x1FFFFFFFU);
        dui_draw_rrect_outline(g, cx, y + 72, cw, 58, 10, 1, 0x1AFFFFFFU);
        app_text(g, 13, cx + 12, y + 80, cards[i], APP_MUTED, x, y, w, h);
        app_text_bold(g, 17, cx + 12, y + 99, vals[i], APP_TEXT, x, y, w, h);
    }
    int ty = y + 146;
    dui_draw_rrect_fill(g, x + 18, ty, w - 36, 30, 7, 0xFF1E2430U);
    app_text_vcenter(g, 14, x + 30, ty, 30, "PID  PPID  STATE      NAME",
                     APP_DIM, x, y, w, h);
    static char psbuf[1024];
    long n = desk_ps(psbuf, sizeof(psbuf));
    if (n <= 0) {
        app_copy(psbuf, sizeof(psbuf),
                 "1 0 runnable init\n2 1 blocked desktop\n");
    }
    int ly = ty + 38;
    int lh = 26;
    int max_rows = (h - (ly - y) - 12) / lh;
    if (max_rows < 1) max_rows = 1;
    int idx = 0;
    int sel = win->state[0];
    char *p = psbuf;
    while (*p && idx < max_rows) {
        char *line = p;
        while (*p && *p != '\n' && *p != '\r') p++;
        char saved = *p;
        *p = 0;
        if (line[0] && !app_contains(line, "PID PPID")) {
            int ry = ly + idx * lh;
            int hot = app_contains(line, "desktop");
            if (idx == sel || hot) {
                dui_draw_rrect_fill(g, x + 18, ry - 2, w - 36, lh - 2, 5,
                                    hot ? 0x240A84FFU : 0x1FFFFFFFU);
            }
            app_text(g, 14, x + 30, ry, line, hot ? 0xFF93C5FDU : APP_TEXT, x,
                     y, w, h);
            idx++;
        }
        if (saved == 0) break;
        p++;
        if (*p == '\n') p++;
    }
    // Custom rows from oa_ps may have compact spacing; ensure desktop row.
    app_text(g, 14, x + w - 130, y + 18,
             win->state[1] ? "Refreshed" : "Click row", APP_MUTED, x, y, w, h);
}

static void click_taskmgr(app_win_t *w, int x, int y) {
    int cx, cy, cw, ch;
    app_content_rect(w, &cx, &cy, &cw, &ch);
    int ty = cy + 146 + 38;
    if (y >= ty && x >= cx + 18 && x <= cx + cw - 18) {
        int row = (y - ty) / 26;
        if (row >= 0) w->state[0] = row;
    }
}

/* ---- window drawing / input ---------------------------------------------- */

static void draw_app_content(gfx_t *g, app_win_t *win, int x, int y, int w,
                             int h) {
    if (app_eq(win->id, "finder")) {
        draw_finder(g, win, x, y, w, h);
    } else if (app_eq(win->id, "terminal")) {
        draw_terminal(g, win, x, y, w, h);
    } else if (app_eq(win->id, "music")) {
        draw_music(g, win, x, y, w, h);
    } else if (app_eq(win->id, "video")) {
        draw_video(g, win, x, y, w, h);
    } else if (app_eq(win->id, "studio3d")) {
        draw_studio3d(g, win, x, y, w, h);
    } else if (app_eq(win->id, "prism")) {
        draw_prism(g, win, x, y, w, h);
    } else if (app_eq(win->id, "weather")) {
        draw_weather(g, win, x, y, w, h);
    } else if (app_eq(win->id, "settings")) {
        draw_settings(g, win, x, y, w, h);
    } else if (app_eq(win->id, "hello")) {
        draw_hello(g, win, x, y, w, h);
    } else if (app_eq(win->id, "taskmgr")) {
        draw_taskmgr(g, win, x, y, w, h);
    } else {
        dui_draw_rrect_fill(g, x, y, w, h, 0, 0xFF1B1E25U);
        app_text_center(g, 18, x + w / 2, y + 40, win->title, APP_TEXT, x, y, w,
                        h);
        app_text_center(g, 14, x + w / 2, y + 74, "EwokOS application",
                        APP_MUTED, x, y, w, h);
    }
}

static void draw_window(gfx_t *g, app_win_t *win, int active) {
    int x = win->x;
    int y = win->y;
    int w = win->w;
    int h = win->h;
    uint32_t body = g_light ? 0xF8F4F6FAU : 0xF31A1D24U;
    uint32_t bar = active ? (g_light ? 0xFFE8EEF8U : 0xFF2B2E36U)
                          : (g_light ? 0xFFEEF2F8U : 0xFF23262DU);
    dui_draw_shadow(g, x, y, w, h, 14, 30, 12, active ? 0xA0000000U
                                                       : 0x66000000U);
    dui_draw_rrect_fill(g, x, y, w, h, 14, body);
    dui_draw_rrect_fill(g, x, y, w, APP_TITLE_H, 14, bar);
    gfx_fill(g, x, y + APP_TITLE_H - 1, w, 1,
             g_light ? 0x22000000U : 0x22FFFFFFU);
    dui_draw_rrect_outline(g, x, y, w, h, 14, 1,
                           active ? 0x44FFFFFFU : 0x2AFFFFFFU);
    uint32_t lights[3] = {0xFFFF5F57U, 0xFFFEBC2EU, 0xFF28C840U};
    for (int i = 0; i < 3; i++) {
        int lx = x + 20 + i * 20;
        int ly = y + 18;
        dui_draw_circle_fill(g, lx, ly, 6, lights[i]);
        dui_draw_circle_fill(g, lx - 2, ly - 2, 2, 0x33FFFFFFU);
    }
    int tw = app_text_width(16, win->title);
    int th = app_text_height(16);
    app_text_bold(g, 16, x + (w - tw) / 2, y + (APP_TITLE_H - th) / 2,
                  win->title, g_light ? 0xFF1B2432U : APP_TEXT, x, y, w,
                  APP_TITLE_H);
    int cx, cy, cw, ch;
    app_content_rect(win, &cx, &cy, &cw, &ch);
    draw_app_content(g, win, cx, cy, cw, ch);
}

static void click_app_content(app_win_t *w, int x, int y) {
    if (app_eq(w->id, "finder")) {
        click_finder(w, x, y);
    } else if (app_eq(w->id, "terminal")) {
        w->state[0] ^= 1;
    } else if (app_eq(w->id, "music")) {
        click_music(w, x, y);
    } else if (app_eq(w->id, "video")) {
        click_video(w, x, y);
    } else if (app_eq(w->id, "studio3d")) {
        click_studio3d(w, x, y);
    } else if (app_eq(w->id, "prism")) {
        click_prism(w, x, y);
    } else if (app_eq(w->id, "weather")) {
        w->state[0] = (w->state[0] + 1) % 4;
    } else if (app_eq(w->id, "settings")) {
        click_settings(w, x, y);
    } else if (app_eq(w->id, "hello")) {
        click_hello(w, x, y);
    } else if (app_eq(w->id, "taskmgr")) {
        click_taskmgr(w, x, y);
    }
}

/* ---- public API ---------------------------------------------------------- */

void oa_desk_apps_init(void) {
    app_zero(g_win, sizeof(g_win));
    g_z = 0;
}

void oa_desk_apps_close_all(void) {
    app_zero(g_win, sizeof(g_win));
    g_z = 0;
}

int oa_desk_apps_is_open(const char *app_id) {
    if (!app_id) return 0;
    for (int i = 0; i < APP_MAX; i++) {
        if (g_win[i].used && app_eq(g_win[i].id, app_id)) {
            return 1;
        }
    }
    return 0;
}

void oa_desk_apps_open(const char *app_id, const char *label, const char *icon,
                       int screen_w, int screen_h) {
    if (!app_id || !app_id[0]) return;
    if (screen_w > 0) g_screen_w = screen_w;
    if (screen_h > 0) g_screen_h = screen_h;
    for (int i = 0; i < APP_MAX; i++) {
        if (g_win[i].used && app_eq(g_win[i].id, app_id)) {
            app_bring_front(&g_win[i]);
            return;
        }
    }
    int slot = -1;
    for (int i = 0; i < APP_MAX; i++) {
        if (!g_win[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return;
    app_win_t *w = &g_win[slot];
    app_zero(w, sizeof(*w));
    app_copy(w->id, sizeof(w->id), app_id);
    app_copy(w->title, sizeof(w->title), label && label[0] ? label : app_id);
    app_copy(w->icon, sizeof(w->icon), icon ? icon : app_id);
    int dw = 660, dh = 430;
    app_default_size(w->id, &dw, &dh);
    int max_w = g_screen_w - 32;
    int max_h = g_screen_h - APP_MENU_H - APP_DOCK_GUARD - 16;
    if (dw > max_w) dw = max_w;
    if (dh > max_h) dh = max_h;
    if (dw < 240) dw = 240;
    if (dh < 180) dh = 180;
    w->w = dw;
    w->h = dh;
    int open_count = 0;
    for (int i = 0; i < APP_MAX; i++) {
        if (g_win[i].used) open_count++;
    }
    int off = (open_count % 5) * 26;
    w->x = (g_screen_w - w->w) / 2 + off - 40;
    w->y = APP_MENU_H + 24 + off;
    if (w->x < 8) w->x = 8;
    if (w->x + w->w > g_screen_w - 8) w->x = g_screen_w - w->w - 8;
    if (w->y + w->h > g_screen_h - APP_DOCK_GUARD - 8) {
        w->y = g_screen_h - APP_DOCK_GUARD - 8 - w->h;
    }
    if (w->y < APP_MENU_H + 6) w->y = APP_MENU_H + 6;
    w->norm_x = w->x;
    w->norm_y = w->y;
    w->norm_w = w->w;
    w->norm_h = w->h;
    w->used = 1;
    w->z = ++g_z;
    if (app_eq(w->id, "music") || app_eq(w->id, "video")) {
        w->state[0] = 0;
    } else if (app_eq(w->id, "settings")) {
        w->state[1] = 0;
        w->state[2] = 80;
        w->state[3] = 72;
        w->state[4] = 1;
        w->state[5] = 1;
    }
}

void oa_desk_apps_draw(gfx_t *g, int light_mode) {
    if (!g || !g->px) return;
    g_light = light_mode ? 1 : 0;
    int order[APP_MAX];
    int count = 0;
    for (int i = 0; i < APP_MAX; i++) {
        if (g_win[i].used && !g_win[i].minimized) order[count++] = i;
    }
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            if (g_win[order[j]].z < g_win[order[i]].z) {
                int t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
        }
    }
    int top_z = -1;
    for (int i = 0; i < count; i++) {
        if (g_win[order[i]].z > top_z) top_z = g_win[order[i]].z;
    }
    for (int i = 0; i < count; i++) {
        app_win_t *w = &g_win[order[i]];
        draw_window(g, w, w->z == top_z);
    }
}

int oa_desk_apps_pointer_down(int x, int y) {
    int idx = app_win_at(x, y);
    if (idx < 0) return 0;
    app_win_t *w = &g_win[idx];
    app_bring_front(w);
    if (y < w->y + APP_TITLE_H) {
        for (int i = 0; i < 3; i++) {
            int lx = w->x + 20 + i * 20;
            int ly = w->y + 18;
            int dx = x - lx;
            int dy = y - ly;
            if (dx * dx + dy * dy <= 12 * 12) {
                if (i == 0) {
                    w->used = 0;
                    w->dragging = 0;
                } else if (i == 1) {
                    w->minimized = 1;
                    w->dragging = 0;
                } else {
                    if (!w->maximized) {
                        w->norm_x = w->x;
                        w->norm_y = w->y;
                        w->norm_w = w->w;
                        w->norm_h = w->h;
                        w->x = 12;
                        w->y = APP_MENU_H + 8;
                        w->w = g_screen_w - 24;
                        w->h = g_screen_h - APP_MENU_H - APP_DOCK_GUARD - 16;
                        if (w->h < 180) w->h = 180;
                        w->maximized = 1;
                    } else {
                        w->x = w->norm_x;
                        w->y = w->norm_y;
                        w->w = w->norm_w;
                        w->h = w->norm_h;
                        w->maximized = 0;
                    }
                }
                return 1;
            }
        }
        if (!w->maximized) {
            w->dragging = 1;
            w->drag_dx = x - w->x;
            w->drag_dy = y - w->y;
        }
        return 1;
    }
    click_app_content(w, x, y);
    return 1;
}

int oa_desk_apps_pointer_move(int x, int y, int down) {
    for (int i = 0; i < APP_MAX; i++) {
        app_win_t *w = &g_win[i];
        if (!w->used || w->minimized || !w->dragging) continue;
        if (!down) {
            w->dragging = 0;
            return 1;
        }
        int nx = x - w->drag_dx;
        int ny = y - w->drag_dy;
        if (nx < 0) nx = 0;
        if (nx + w->w > g_screen_w) nx = g_screen_w - w->w;
        if (ny < APP_MENU_H) ny = APP_MENU_H;
        if (ny + w->h > g_screen_h - 8) ny = g_screen_h - 8 - w->h;
        if (ny < APP_MENU_H) ny = APP_MENU_H;
        w->x = nx;
        w->y = ny;
        return 1;
    }
    return 0;
}

void oa_desk_apps_pointer_up(int x, int y) {
    (void)x;
    (void)y;
    for (int i = 0; i < APP_MAX; i++) {
        g_win[i].dragging = 0;
    }
}

#endif /* __wasm__ */
