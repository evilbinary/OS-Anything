/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Interactive EwokOS desktop shell for the WebAssembly desktop profile.
 *
 * This is the real desktop-shell interaction model ported to the wasm
 * framebuffer: upstream /etc/desk/shell.json items, starwars wallpaper
 * (decoded with stb_image), EwokOS menu bar with pull-down menus, centered
 * desktop title, bottom Dock with hover tooltips and running indicators,
 * About dialog, Control Center, window dragging and click handling.  UI state
 * lives in shared linear memory, so the resident desktop process can be
 * re-entered by input-wasm without losing state.
 */

#include "desk_shell.h"

#if defined(__wasm__)

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "desk_apps.h"
#include "desk_compat.h"
#include "dui/font.h"
#include "input_wasm.h"
#include "libuser.h"

extern int oa_host_desktop_launch(const char *app_id, int len)
    __attribute__((import_module("oa"), import_name("desktop_launch")));

/* ---- wallpaper decode scratch (fixed linear-memory regions) ------------- */

#define SHELL_SCRATCH_ADDR 0x41100000UL
#define SHELL_WALLPAPER_ADDR 0x42000000UL

static uintptr_t g_scratch_next;
static unsigned char g_jpeg_buf[96 * 1024];

typedef struct {
    size_t size;
    size_t pad;
} shell_scratch_hdr_t;

static void *shell_stbi_alloc(size_t size) {
    if (size == 0) {
        size = 1;
    }
    size = (size + 15u) & ~(size_t)15u;
    shell_scratch_hdr_t *hdr = (shell_scratch_hdr_t *)g_scratch_next;
    hdr->size = size;
    hdr->pad = 0;
    g_scratch_next += sizeof(*hdr) + size;
    return hdr + 1;
}

static void *shell_stbi_realloc(void *ptr, size_t size) {
    if (!ptr) {
        return shell_stbi_alloc(size);
    }
    shell_scratch_hdr_t *hdr = ((shell_scratch_hdr_t *)ptr) - 1;
    if (hdr->size >= size) {
        return ptr;
    }
    void *next = shell_stbi_alloc(size);
    memcpy(next, ptr, hdr->size);
    return next;
}

#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MALLOC(sz) shell_stbi_alloc(sz)
#define STBI_REALLOC(p, sz) shell_stbi_realloc((p), (sz))
#define STBI_FREE(p) ((void)(p))
#define STB_IMAGE_IMPLEMENTATION
#include "../../yui/port/stb_image.h"

/* ---- shell state --------------------------------------------------------- */

#define SHELL_MAX_DOCK 12
#define SHELL_MENU_COUNT 7
#define SHELL_ABOUT_W 480
#define SHELL_ABOUT_H 420
#define SHELL_CC_W 336
#define SHELL_CC_H 318
#define SHELL_MENU_H 30

typedef struct {
    char id[24];
    char label[32];
    char icon[24];
    char app_id[24];
} shell_dock_item_t;

typedef struct {
    int inited;
    int width;
    int height;
    int wallpaper_ok;
    char title[64];
    char subtitle[128];
    shell_dock_item_t dock[SHELL_MAX_DOCK];
    int dock_count;

    int menu_open;
    int hover_menu;
    int hover_dock;
    int pressed_dock;
    int selected_dock;
    int about_open;
    int about_x;
    int about_y;
    int dragging_about;
    int drag_dx;
    int drag_dy;
    int cc_open;
    int wifi_on;
    int bt_on;
    int airdrop_on;
    int keyboard_on;
    int light_mode;
    int brightness;
    int volume;
    int mouse_x;
    int mouse_y;
    int mouse_down;
    char toast[64];
    int toast_frames;
} shell_state_t;

static shell_state_t S;
static int g_menu_x0[SHELL_MENU_COUNT];
static int g_menu_x1[SHELL_MENU_COUNT];

static const uint32_t C_MENU_BG_TOP = 0xE80E1014U;
static const uint32_t C_MENU_BG_BOT = 0xE808090CU;
static const uint32_t C_TEXT = 0xFFF8FAFCU;
static const uint32_t C_TEXT_DIM = 0xFFA9AFBCU;
static const uint32_t C_TEXT_MUTED = 0xFF7E8593U;
static const uint32_t C_ACCENT = 0xFF0A84FFU;

/* ---- small utilities ----------------------------------------------------- */

static void shell_zero(void *dst, size_t len) {
    memset(dst, 0, len);
}

static void shell_copy(char *dst, size_t cap, const char *src) {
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

static int text_px(int scale) {
    if (scale < 1) {
        scale = 1;
    }
    return 16 * scale;
}

static int text_w(const char *s, int scale) {
    if (!s || scale < 1) {
        return 0;
    }
    return dui_text_width(dui_font_role(DUI_FONT_ROLE_UI), text_px(scale), s);
}

static void draw_text(gfx_t *g, int x, int y, const char *s, uint32_t color,
                      int scale) {
    if (!s || scale < 1) {
        return;
    }
    dui_text_draw(g, dui_font_role(DUI_FONT_ROLE_UI), text_px(scale), x, y, s,
                  color);
}

static void draw_text_bold(gfx_t *g, int x, int y, const char *s,
                           uint32_t color, int scale) {
    if (!s || scale < 1) {
        return;
    }
    dui_text_draw_styled(g, dui_font_role(DUI_FONT_ROLE_UI), text_px(scale), x,
                         y, s, color, true, false, 0, 0, 0, 0);
}

static void draw_text_centered(gfx_t *g, int cx, int y, const char *s,
                               uint32_t color, int scale) {
    int w = text_w(s, scale);
    draw_text(g, cx - w / 2, y, s, color, scale);
}

static int rect_contains(int x, int y, int rx, int ry, int rw, int rh) {
    return x >= rx && y >= ry && x < rx + rw && y < ry + rh;
}

/* ---- tiny JSON reader for shell.json ------------------------------------ */

static const char *json_find(const char *p, const char *end, const char *key) {
    if (!p || !end || !key) {
        return NULL;
    }
    int klen = (int)strlen(key);
    char pat[64];
    if (klen + 2 >= (int)sizeof(pat)) {
        return NULL;
    }
    pat[0] = '"';
    for (int i = 0; i < klen; i++) {
        pat[i + 1] = key[i];
    }
    pat[klen + 1] = '"';
    int plen = klen + 2;
    for (const char *q = p; q + plen <= end; q++) {
        int ok = 1;
        for (int i = 0; i < plen; i++) {
            if (q[i] != pat[i]) {
                ok = 0;
                break;
            }
        }
        if (ok) {
            return q + plen;
        }
    }
    return NULL;
}

static const char *json_skip_ws(const char *p, const char *end) {
    while (p && p < end && (*p == ' ' || *p == '\t' || *p == '\r' ||
                            *p == '\n')) {
        p++;
    }
    return p;
}

static int json_string_at(const char *p, const char *end, char *out,
                          int cap) {
    if (!p) {
        return 0;
    }
    p = json_skip_ws(p, end);
    if (!p || p >= end || *p != '"') {
        return 0;
    }
    p++;
    int n = 0;
    while (p < end && *p && *p != '"') {
        char c = *p++;
        if (c == '\\' && p < end) {
            char e = *p++;
            if (e == 'n') {
                c = '\n';
            } else if (e == 't') {
                c = '\t';
            } else {
                c = e;
            }
        }
        if (n + 1 < cap) {
            out[n++] = c;
        }
    }
    if (cap > 0) {
        out[n] = 0;
    }
    return 1;
}

static const char *json_value_after_key(const char *p, const char *end,
                                        const char *key) {
    const char *q = json_find(p, end, key);
    if (!q) {
        return NULL;
    }
    q = json_skip_ws(q, end);
    if (!q || q >= end || *q != ':') {
        return NULL;
    }
    return json_skip_ws(q + 1, end);
}

static int json_get_string(const char *start, const char *end,
                           const char *key, char *out, int cap) {
    const char *v = json_value_after_key(start, end, key);
    return json_string_at(v, end, out, cap);
}

static int reads_small_file(const char *path, char *buf, int cap) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        return 0;
    }
    int total = 0;
    while (total + 1 < cap) {
        long n = oa_read(fd, buf + total, (unsigned long)(cap - 1 - total));
        if (n <= 0) {
            break;
        }
        total += (int)n;
    }
    oa_close(fd);
    buf[total] = 0;
    return total;
}

static void shell_load_config(const char *path) {
    static char json[4096];
    shell_copy(S.title, sizeof(S.title), "EwokOS");
    shell_copy(S.subtitle, sizeof(S.subtitle),
               "A long time ago in a galaxy far, far away...");
    S.dock_count = 0;
    if (!path || reads_small_file(path, json, (int)sizeof(json)) <= 0) {
        return;
    }
    const char *end = json + strlen(json);
    char value[128];
    if (json_get_string(json, end, "title", value, (int)sizeof(value))) {
        shell_copy(S.title, sizeof(S.title), value);
    }
    if (json_get_string(json, end, "subtitle", value, (int)sizeof(value))) {
        shell_copy(S.subtitle, sizeof(S.subtitle), value);
    }
    const char *dock = json_find(json, end, "dock");
    const char *items = dock ? json_find(dock, end, "items") : NULL;
    if (!items) {
        return;
    }
    const char *p = items;
    while (p < end && *p != '[') {
        p++;
    }
    if (p >= end) {
        return;
    }
    p++;
    while (p < end && S.dock_count < SHELL_MAX_DOCK) {
        while (p < end && *p != '{' && *p != ']') {
            p++;
        }
        if (p >= end || *p == ']') {
            break;
        }
        const char *obj_start = p + 1;
        int depth = 1;
        p++;
        while (p < end && depth > 0) {
            if (*p == '"') {
                p++;
                while (p < end && *p) {
                    if (*p == '\\' && p + 1 < end) {
                        p += 2;
                    } else if (*p == '"') {
                        p++;
                        break;
                    } else {
                        p++;
                    }
                }
                continue;
            }
            if (*p == '{') {
                depth++;
            } else if (*p == '}') {
                depth--;
                if (depth == 0) {
                    break;
                }
            }
            p++;
        }
        const char *obj_end = p;
        if (p < end) {
            p++;
        }
        shell_dock_item_t *item = &S.dock[S.dock_count];
        shell_zero(item, sizeof(*item));
        char id[24] = "";
        char label[32] = "";
        char icon[24] = "";
        char app_id[24] = "";
        if (!json_get_string(obj_start, obj_end, "id", id, sizeof(id)) ||
            !id[0]) {
            continue;
        }
        json_get_string(obj_start, obj_end, "label", label, sizeof(label));
        json_get_string(obj_start, obj_end, "icon", icon, sizeof(icon));
        json_get_string(obj_start, obj_end, "appId", app_id, sizeof(app_id));
        if (!label[0]) {
            shell_copy(label, sizeof(label), id);
        }
        if (!icon[0]) {
            shell_copy(icon, sizeof(icon), id);
        }
        if (!app_id[0]) {
            shell_copy(app_id, sizeof(app_id), id);
        }
        shell_copy(item->id, sizeof(item->id), id);
        shell_copy(item->label, sizeof(item->label), label);
        shell_copy(item->icon, sizeof(item->icon), icon);
        shell_copy(item->app_id, sizeof(item->app_id), app_id);
        S.dock_count++;
    }
}

/* ---- wallpaper ----------------------------------------------------------- */

static int shell_load_wallpaper(const char *path, int w, int h) {
    S.wallpaper_ok = 0;
    if (!path || !path[0]) {
        return -1;
    }
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        return -1;
    }
    long sz = oa_lseek(fd, 0, 2);
    if (sz <= 0 || (unsigned long)sz >= sizeof(g_jpeg_buf)) {
        oa_close(fd);
        return -1;
    }
    if (oa_lseek(fd, 0, 0) < 0) {
        oa_close(fd);
        return -1;
    }
    long got = 0;
    while (got < sz) {
        long n = oa_read(fd, g_jpeg_buf + got,
                         (unsigned long)(sz - got));
        if (n <= 0) {
            break;
        }
        got += n;
    }
    oa_close(fd);
    if (got != sz) {
        return -1;
    }
    g_scratch_next = SHELL_SCRATCH_ADDR;
    int iw = 0, ih = 0, comp = 0;
    unsigned char *rgb =
        stbi_load_from_memory(g_jpeg_buf, (int)sz, &iw, &ih, &comp, 3);
    if (!rgb || iw <= 0 || ih <= 0) {
        return -1;
    }
    uint32_t *dst = (uint32_t *)SHELL_WALLPAPER_ADDR;
    double sx = (double)w / (double)iw;
    double sy = (double)h / (double)ih;
    double scale = sx > sy ? sx : sy;
    double crop_x = ((double)iw - (double)w / scale) * 0.5;
    double crop_y = ((double)ih - (double)h / scale) * 0.5;
    for (int y = 0; y < h; y++) {
        double fy = ((double)y + 0.5) / scale + crop_y - 0.5;
        int y0 = (int)fy;
        double ty = fy - (double)y0;
        int y1 = y0 + 1;
        if (y0 < 0) y0 = 0;
        if (y1 < 0) y1 = 0;
        if (y0 >= ih) y0 = ih - 1;
        if (y1 >= ih) y1 = ih - 1;
        for (int x = 0; x < w; x++) {
            double fx = ((double)x + 0.5) / scale + crop_x - 0.5;
            int x0 = (int)fx;
            double tx = fx - (double)x0;
            int x1 = x0 + 1;
            if (x0 < 0) x0 = 0;
            if (x1 < 0) x1 = 0;
            if (x0 >= iw) x0 = iw - 1;
            if (x1 >= iw) x1 = iw - 1;
            const unsigned char *p00 = rgb + ((size_t)y0 * iw + x0) * 3;
            const unsigned char *p10 = rgb + ((size_t)y0 * iw + x1) * 3;
            const unsigned char *p01 = rgb + ((size_t)y1 * iw + x0) * 3;
            const unsigned char *p11 = rgb + ((size_t)y1 * iw + x1) * 3;
            int r = 0, gg = 0, b = 0;
            int c;
            for (c = 0; c < 3; c++) {
                double top = (double)p00[c] * (1.0 - tx) +
                             (double)p10[c] * tx;
                double bot = (double)p01[c] * (1.0 - tx) +
                             (double)p11[c] * tx;
                int v = (int)(top * (1.0 - ty) + bot * ty + 0.5);
                if (c == 0) r = v;
                else if (c == 1) gg = v;
                else b = v;
            }
            dst[y * w + x] = 0xFF000000U | ((uint32_t)r << 16) |
                             ((uint32_t)gg << 8) | (uint32_t)b;
        }
    }
    S.wallpaper_ok = 1;
    return 0;
}

static void shell_draw_wallpaper(gfx_t *g) {
    const uint32_t *src = (const uint32_t *)SHELL_WALLPAPER_ADDR;
    int w = g->w;
    int h = g->h;
    if (S.wallpaper_ok) {
        for (int y = 0; y < h; y++) {
            memcpy(g->px + (uint32_t)y * (uint32_t)g->stride_px,
                   src + (uint32_t)y * (uint32_t)w, (size_t)w * 4u);
        }
        return;
    }
    uint32_t top = S.light_mode ? 0xFFE5EAF2U : 0xFF03050AU;
    uint32_t bot = S.light_mode ? 0xFFCFD9EAU : 0xFF0A1222U;
    dui_draw_gradient(g, 0, 0, w, h, 0, top, bot, 0);
}

/* ---- menu model ---------------------------------------------------------- */

enum {
    ACT_NONE = 0,
    ACT_ABOUT,
    ACT_SETTINGS,
    ACT_TASKMGR,
    ACT_FINDER,
    ACT_QUIT,
    ACT_TOGGLE_THEME,
    ACT_CLOSE_ABOUT,
};

typedef struct {
    const char *label;
    const char *shortcut;
    int action;
    int disabled;
    int separator;
} shell_menu_item_t;

static int shell_menu_items(int id, shell_menu_item_t *out, int max) {
    int n = 0;
#define ADD_ITEM(lbl, sc, act, dis)                                      \
    do {                                                                 \
        if (n < max) {                                                   \
            out[n].label = (lbl);                                        \
            out[n].shortcut = (sc);                                      \
            out[n].action = (act);                                       \
            out[n].disabled = (dis);                                     \
            out[n].separator = 0;                                        \
        }                                                                \
        n++;                                                             \
    } while (0)
#define ADD_SEP()                                                        \
    do {                                                                 \
        if (n < max) {                                                   \
            out[n].label = NULL;                                         \
            out[n].shortcut = NULL;                                      \
            out[n].action = ACT_NONE;                                    \
            out[n].disabled = 1;                                         \
            out[n].separator = 1;                                        \
        }                                                                \
        n++;                                                             \
    } while (0)
    switch (id) {
    case 0:
        ADD_ITEM("About EwokOS", NULL, ACT_ABOUT, 0);
        ADD_SEP();
        ADD_ITEM("System Settings...", NULL, ACT_SETTINGS, 0);
        ADD_ITEM("Task Manager...", NULL, ACT_TASKMGR, 0);
        ADD_SEP();
        ADD_ITEM("Force Quit", NULL, ACT_NONE, 1);
        break;
    case 1:
        ADD_ITEM("Hide EwokOS", "Cmd+H", ACT_NONE, 1);
        ADD_SEP();
        ADD_ITEM("Quit EwokOS", "Cmd+Q", ACT_QUIT, 0);
        break;
    case 2:
        ADD_ITEM("New Finder Window", "Cmd+N", ACT_FINDER, 0);
        ADD_SEP();
        ADD_ITEM("Close Window", "Cmd+W", ACT_NONE, 1);
        break;
    case 3:
        ADD_ITEM("Undo", "Cmd+Z", ACT_NONE, 1);
        ADD_ITEM("Redo", "Shift+Cmd+Z", ACT_NONE, 1);
        ADD_SEP();
        ADD_ITEM("Cut", "Cmd+X", ACT_NONE, 1);
        ADD_ITEM("Copy", "Cmd+C", ACT_NONE, 1);
        ADD_ITEM("Paste", "Cmd+V", ACT_NONE, 1);
        ADD_ITEM("Select All", "Cmd+A", ACT_NONE, 1);
        break;
    case 4:
        ADD_ITEM("Enter Full Size", NULL, ACT_NONE, 1);
        break;
    case 5:
        ADD_ITEM("Minimize", "Cmd+M", ACT_NONE, 1);
        ADD_ITEM("Zoom", NULL, ACT_NONE, 1);
        break;
    case 6:
        ADD_ITEM("About EwokOS", NULL, ACT_ABOUT, 0);
        ADD_SEP();
        ADD_ITEM("EwokOS Help", NULL, ACT_NONE, 1);
        break;
    default:
        break;
    }
#undef ADD_ITEM
#undef ADD_SEP
    return n;
}

static int shell_menu_size(int id, int *out_w, int *out_h) {
    shell_menu_item_t items[16];
    int count = shell_menu_items(id, items, 16);
    int w = 208;
    int h = 5 * 2;
    for (int i = 0; i < count && i < 16; i++) {
        if (items[i].separator) {
            h += 9;
        } else {
            h += 26;
            int lw = text_w(items[i].label, 1);
            int sw = items[i].shortcut ? text_w(items[i].shortcut, 1) : 0;
            int want = 10 + 18 + lw + (sw ? 18 + sw : 0) + 10 + 12;
            if (want > w) {
                w = want;
            }
        }
    }
    *out_w = w;
    *out_h = h;
    return count;
}

/* ---- layout helpers ------------------------------------------------------ */

static const char *shell_menu_labels[SHELL_MENU_COUNT] = {
    NULL, "EwokOS", "File", "Edit", "View", "Window", "Help",
};

static void shell_layout_menubar(int w) {
    int x = 6;
    for (int i = 0; i < SHELL_MENU_COUNT; i++) {
        int inner;
        if (i == 0) {
            inner = 16;
        } else {
            inner = text_w(shell_menu_labels[i], 1);
            if (i == 1) {
                inner += 1;
            }
        }
        int pad = 9;
        int ww = inner + pad * 2;
        g_menu_x0[i] = x;
        g_menu_x1[i] = x + ww;
        if (g_menu_x1[i] > w - 260) {
            g_menu_x1[i] = w - 260;
        }
        x = g_menu_x1[i] + 2;
    }
}

static void shell_menu_bounds(int w, int id, int *x, int *y, int *mw,
                              int *mh) {
    shell_menu_size(id, mw, mh);
    int px = g_menu_x0[id];
    if (px + *mw > w - 6) {
        px = w - *mw - 6;
    }
    if (px < 6) {
        px = 6;
    }
    *x = px;
    *y = SHELL_MENU_H;
}

static void shell_dock_metrics(int w, int h, int *dx, int *dy, int *dw,
                               int *dh) {
    int n = S.dock_count > 0 ? S.dock_count : 1;
    int icon = 48;
    int gap = 8;
    int pad = 12;
    int ww = pad * 2 + n * icon + (n - 1) * gap;
    int hh = pad * 2 + icon - 2;
    *dw = ww;
    *dh = hh;
    *dx = (w - ww) / 2;
    *dy = h - hh - 16;
}

static void shell_about_metrics(int w, int h, int *x, int *y) {
    if (S.about_x == 0 && S.about_y == 0) {
        S.about_x = (w - SHELL_ABOUT_W) / 2;
        S.about_y = (h - SHELL_ABOUT_H) / 2;
    }
    if (S.about_x < 0) S.about_x = 0;
    if (S.about_y < SHELL_MENU_H) S.about_y = SHELL_MENU_H;
    if (S.about_x + SHELL_ABOUT_W > w) S.about_x = w - SHELL_ABOUT_W;
    if (S.about_y + SHELL_ABOUT_H > h) S.about_y = h - SHELL_ABOUT_H;
    *x = S.about_x;
    *y = S.about_y;
}

static void shell_cc_metrics(int w, int *x, int *y, int *cw, int *ch) {
    *cw = SHELL_CC_W;
    *ch = SHELL_CC_H;
    *x = w - SHELL_CC_W - 10;
    if (*x < 8) *x = 8;
    *y = SHELL_MENU_H + 6;
}

/* ---- icons --------------------------------------------------------------- */

typedef struct {
    const char *key;
    uint32_t top;
    uint32_t bottom;
} icon_style_t;

static const icon_style_t ICON_STYLES[] = {
    {"finder", 0xFFF4F8FFU, 0xFFD6E4F7U},
    {"terminal", 0xFF3A4252U, 0xFF11151DU},
    {"music", 0xFFFF6882U, 0xFFB80D44U},
    {"video", 0xFF2D364AU, 0xFF0B0F1AU},
    {"studio3d", 0xFF7C6DF8U, 0xFF2B2288U},
    {"prism", 0xFF253047U, 0xFF080D18U},
    {"weather", 0xFF5AC8FAU, 0xFF1252CCU},
    {"settings", 0xFFEEF1F5U, 0xFFA6B0BEU},
    {"hello", 0xFFFFC444U, 0xFFE6520BU},
    {"taskmgr", 0xFF1EC786U, 0xFF064E3BU},
    {"files", 0xFF5AC8FAU, 0xFF2F7CF6U},
    {"demo", 0xFF818CF8U, 0xFF3730A3U},
};

static const icon_style_t *icon_style_for(const char *key) {
    if (!key) {
        return &ICON_STYLES[11];
    }
    for (unsigned i = 0; i < sizeof(ICON_STYLES) / sizeof(ICON_STYLES[0]);
         i++) {
        const char *a = key;
        const char *b = ICON_STYLES[i].key;
        while (*a && *a == *b) {
            a++;
            b++;
        }
        if (*a == 0 && *b == 0) {
            return &ICON_STYLES[i];
        }
    }
    return &ICON_STYLES[11];
}

static int icon_is(const char *key, const char *want) {
    if (!key) return 0;
    while (*key && *key == *want) {
        key++;
        want++;
    }
    return *key == 0 && *want == 0;
}

static void draw_app_icon(gfx_t *g, const char *key, int x, int y, int size) {
    const icon_style_t *st = icon_style_for(key);
    int r = size / 4;
    dui_draw_gradient(g, x, y, size, size, r, st->top, st->bottom, 0);
    dui_draw_rrect_outline(g, x, y, size, size, r, 1, 0x44FFFFFFU);
    int cx = x + size / 2;
    int cy = y + size / 2;
    if (icon_is(key, "finder") || icon_is(key, "files")) {
        dui_draw_rrect_fill(g, x + size / 5, y + size / 3, size * 3 / 5,
                            size * 2 / 5, 4, 0xFF1E88FFU);
        dui_draw_rrect_fill(g, x + size / 5, y + size / 4, size / 3,
                            size / 6, 3, 0xFF3FA9E8U);
        dui_draw_rrect_fill(g, x + size / 4, y + size / 2, size / 2,
                            size / 8, 2, 0x44FFFFFFU);
    } else if (icon_is(key, "terminal")) {
        dui_draw_rrect_fill(g, x + 7, y + 8, size - 14, size - 16, 6,
                            0xFF0B0E14U);
        draw_text(g, x + 10, y + size / 2 - 8, ">", 0xFF38BDF8U, 1);
        gfx_fill(g, x + 20, y + size / 2 + 3, size - 28, 2, C_TEXT);
    } else if (icon_is(key, "music")) {
        static const int heights[5] = {10, 22, 30, 18, 12};
        for (int i = 0; i < 5; i++) {
            int h = heights[i] * size / 56;
            int bx = x + size / 4 + i * (size / 9);
            dui_draw_rrect_fill(g, bx, cy - h / 2, size / 14, h, 3,
                                0xFFF8FAFCU);
        }
    } else if (icon_is(key, "video")) {
        dui_draw_circle_fill(g, cx, cy, size / 3, 0xFF94A3B8U);
        dui_draw_circle_fill(g, cx, cy, size / 3 - 2, 0xFF1D6FF2U);
        dui_draw_circle_fill(g, cx - 3, cy - 2, 3, 0x44FFFFFFU);
        for (int i = 0; i < 8; i++) {
            int tx = cx - 3 + i * 3 / 2;
            gfx_fill(g, tx, cy - (5 - (i < 4 ? i : 7 - i)) + 1, 2,
                     i < 4 ? (i + 1) * 2 : (8 - i) * 2, C_TEXT);
        }
    } else if (icon_is(key, "studio3d")) {
        dui_draw_rrect_fill(g, cx - size / 6, cy - size / 5, size / 3,
                            size / 3, 3, 0xFFE0E7FFU);
        dui_draw_rrect_fill(g, cx - size / 5, cy - size / 6, size / 8,
                            size / 3, 2, 0xFFA5B4FCU);
        dui_draw_rrect_fill(g, cx + size / 20, cy - size / 6, size / 8,
                            size / 3, 2, 0xFF38BDF8U);
        gfx_fill(g, cx - size / 6, cy - size / 5, size / 3, 1, 0x66FFFFFFU);
    } else if (icon_is(key, "prism")) {
        for (int i = 0; i < 4; i++) {
            uint32_t cols[4] = {0xFFFDE047U, 0xFF34D399U, 0xFF38BDF8U,
                                0xFFC084FCU};
            gfx_fill(g, cx + 2, cy - 4 + i * 3, size / 3 - i, 2, cols[i]);
        }
        for (int i = 0; i < size / 3; i++) {
            int span = size / 3 - i;
            gfx_fill(g, cx - span / 2, cy + size / 6 - i, span, 2,
                     0xFFE0F2FEU);
        }
    } else if (icon_is(key, "weather")) {
        dui_draw_circle_fill(g, cx + 4, cy - 5, size / 5, 0xFFFFD426U);
        dui_draw_circle_fill(g, cx - 4, cy + 4, size / 5, 0xFFF8FAFCU);
        dui_draw_circle_fill(g, cx + 3, cy + 5, size / 6, 0xFFF8FAFCU);
        dui_draw_rrect_fill(g, cx - 8, cy + 5, 18, 7, 3, 0xFFF8FAFCU);
    } else if (icon_is(key, "settings")) {
        dui_draw_circle_fill(g, cx, cy, size / 3, 0xFF64748BU);
        dui_draw_circle_fill(g, cx, cy, size / 4, 0xFFE2E8F0U);
        dui_draw_circle_fill(g, cx, cy, size / 8, 0xFF334155U);
        gfx_fill(g, cx - 2, y + size / 6, 4, size / 3, 0xFFE2E8F0U);
        gfx_fill(g, x + size / 6, cy - 2, size / 3, 4, 0xFFE2E8F0U);
    } else if (icon_is(key, "hello")) {
        for (int i = 0; i < size / 3; i++) {
            int w = (size / 3 - i) / 2 + 1;
            gfx_fill(g, cx - w, cy - size / 4 + i, w * 2, 2, 0xFFFFF7EDU);
            gfx_fill(g, cx - w, cy + size / 4 - i, w * 2, 2, 0xFFFFF7EDU);
            gfx_fill(g, cx - size / 4 + i, cy - w, 2, w * 2, 0xFFFFF7EDU);
            gfx_fill(g, cx + size / 4 - i, cy - w, 2, w * 2, 0xFFFFF7EDU);
        }
        dui_draw_circle_fill(g, cx, cy, 3, 0xFFEA580CU);
    } else if (icon_is(key, "taskmgr")) {
        dui_draw_rrect_fill(g, x + 7, y + 8, size - 14, size - 16, 7,
                            0xFF0B1F1DU);
        int pts[8][2] = {{0, 6}, {5, 6}, {9, 2}, {13, 10}, {18, 0},
                         {23, 9}, {27, 4}, {32, 6}};
        for (int i = 0; i < 7; i++) {
            int x0 = x + 8 + pts[i][0] * (size - 16) / 34;
            int y0 = y + 8 + pts[i][1] * (size - 16) / 12 + 3;
            int x1 = x + 8 + pts[i + 1][0] * (size - 16) / 34;
            int y1 = y + 8 + pts[i + 1][1] * (size - 16) / 12 + 3;
            int steps = (x1 - x0) > (y1 > y0 ? y1 - y0 : y0 - y1)
                            ? x1 - x0
                            : (y1 > y0 ? y1 - y0 : y0 - y1);
            if (steps < 1) steps = 1;
            for (int s = 0; s <= steps; s++) {
                int px = x0 + (x1 - x0) * s / steps;
                int py = y0 + (y1 - y0) * s / steps;
                gfx_fill(g, px, py, 2, 2, 0xFF6EE7B7U);
            }
        }
    } else {
        char initial[2] = {key && key[0] ? key[0] : '?', 0};
        draw_text_centered(g, cx, cy - 8, initial, C_TEXT, 1);
    }
}

/* ---- rendering ----------------------------------------------------------- */

static void shell_draw_menubar(gfx_t *g) {
    int w = g->w;
    shell_layout_menubar(w);
    uint32_t top = S.light_mode ? 0xE8F0F4FAU : C_MENU_BG_TOP;
    uint32_t bot = S.light_mode ? 0xD8DCE5F2U : C_MENU_BG_BOT;
    uint32_t fg = S.light_mode ? 0xFF1D1D1FU : C_TEXT;
    uint32_t dim = S.light_mode ? 0xFF515154U : C_TEXT_DIM;
    dui_draw_gradient(g, 0, 0, w, SHELL_MENU_H, 0, top, bot, 0);
    gfx_fill(g, 0, SHELL_MENU_H - 1, w, 1, 0x33FFFFFFU);
    for (int i = 0; i < SHELL_MENU_COUNT; i++) {
        int x0 = g_menu_x0[i];
        int x1 = g_menu_x1[i];
        int active = S.menu_open == i || S.hover_menu == i;
        if (active) {
            uint32_t hover =
                S.menu_open == i ? (S.light_mode ? 0x220A84FFU : 0x330A84FFU)
                                 : (S.light_mode ? 0x14000000U : 0x20FFFFFFU);
            dui_draw_rrect_fill(g, x0 + 2, 4, x1 - x0 - 4, SHELL_MENU_H - 8, 5,
                                hover);
        }
        if (i == 0) {
            int cx = x0 + (x1 - x0) / 2;
            int cy = SHELL_MENU_H / 2;
            for (int a = 0; a < 6; a++) {
                static const int dx[6] = {0, 5, 5, 0, -5, -5};
                static const int dy[6] = {-6, -3, 3, 6, 3, -3};
                int ax = cx + dx[a];
                int ay = cy + dy[a];
                int bx = cx + dx[(a + 1) % 6];
                int by = cy + dy[(a + 1) % 6];
                int steps = 8;
                for (int s = 0; s <= steps; s++) {
                    gfx_fill(g, ax + (bx - ax) * s / steps,
                             ay + (by - ay) * s / steps, 1, 1, fg);
                }
            }
            gfx_fill(g, cx - 3, cy - 3, 6, 1, fg);
            gfx_fill(g, cx - 3, cy, 4, 1, fg);
            gfx_fill(g, cx - 3, cy + 3, 6, 1, fg);
            gfx_fill(g, cx - 3, cy - 3, 1, 7, fg);
        } else {
            int tw = text_w(shell_menu_labels[i], 1);
            int tx = x0 + (x1 - x0 - tw) / 2;
            int ty = (SHELL_MENU_H - 16) / 2;
            if (i == 1) {
                draw_text_bold(g, tx, ty, shell_menu_labels[i], fg, 1);
            } else {
                draw_text(g, tx, ty, shell_menu_labels[i], fg, 1);
            }
        }
    }

    /* Right status cluster: battery, wifi, search, control center, clock. */
    int rx = w - 12;
    char clock_text[48];
    long long now = oa_clock_ms_for(0);
    long long secs = now / 1000LL;
    if (secs < 0) secs = 0;
    long long days = secs / 86400LL;
    int sod = (int)(secs % 86400LL);
    int hh = sod / 3600;
    int mm = (sod % 3600) / 60;
    static const char *wday[7] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue",
                                  "Wed"};
    static const char *months[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    long long z = days + 719468LL;
    long long era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    unsigned doe = (unsigned)(z - era * 146097LL);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned mo = mp + (mp < 10 ? 3 : (unsigned)-9);
    y += (mo <= 2);
    int weekday = (int)((days + 4) % 7);
    if (weekday < 0) weekday += 7;
    oa_snprintf(clock_text, sizeof(clock_text), "%s %u %s %02d:%02d",
                wday[weekday], d, months[(mo - 1) % 12], hh, mm);
    int cw = text_w(clock_text, 1);
    draw_text(g, rx - cw, (SHELL_MENU_H - 16) / 2, clock_text, fg, 1);
    rx -= cw + 16;

    /* Control Center glyph (two sliders). */
    int cc_x = rx - 18;
    int cc_y = (SHELL_MENU_H - 14) / 2;
    int cc_hover = S.cc_open;
    if (cc_hover) {
        dui_draw_rrect_fill(g, rx - 24, 3, 30, SHELL_MENU_H - 6, 5,
                            S.light_mode ? 0x220A84FFU : 0x330A84FFU);
    }
    dui_draw_rrect_outline(g, cc_x, cc_y, 18, 5, 3, 1, fg);
    dui_draw_circle_fill(g, cc_x + 13, cc_y + 2, 2, fg);
    dui_draw_rrect_outline(g, cc_x, cc_y + 8, 18, 5, 3, 1, fg);
    dui_draw_circle_fill(g, cc_x + 5, cc_y + 10, 2, fg);
    rx = cc_x - 14;

    /* Search glyph. */
    int sx = rx - 16;
    dui_draw_circle_fill(g, sx + 6, cc_y + 5, 7, 0x00000000U);
    for (int a = 0; a < 360; a += 8) {
        (void)a;
    }
    dui_draw_circle_fill(g, sx + 6, cc_y + 5, 6, dim);
    dui_draw_circle_fill(g, sx + 6, cc_y + 5, 4, top);
    gfx_fill(g, sx + 11, cc_y + 10, 2, 2, fg);
    gfx_fill(g, sx + 12, cc_y + 11, 4, 2, fg);
    rx = sx - 14;

    /* WiFi glyph. */
    int wx = rx - 18;
    for (int i = 0; i < 3; i++) {
        int span = 16 - i * 4;
        gfx_fill(g, wx + i * 2, cc_y + i * 4, span, 2, fg);
    }
    gfx_fill(g, wx + 7, cc_y + 12, 3, 2, fg);
    rx = wx - 14;

    /* Battery glyph. */
    int bx = rx - 24;
    dui_draw_rrect_outline(g, bx, cc_y + 1, 22, 12, 3, 1, fg);
    dui_draw_rrect_fill(g, bx + 3, cc_y + 4, 14, 6, 1, fg);
    gfx_fill(g, bx + 23, cc_y + 5, 2, 4, fg);
}

static void shell_draw_desktop(gfx_t *g) {
    shell_draw_wallpaper(g);
    int w = g->w;
    int h = g->h;
    /* Desktop title centered like the upstream Desktop.tsx window. */
    int title_scale = 3;
    int tw = text_w(S.title, title_scale);
    int ty = h / 2 - 64;
    draw_text_centered(g, w / 2 + 1, ty + 1, S.title, 0x66000000U, title_scale);
    draw_text_centered(g, w / 2, ty, S.title, 0xFFFFFFFFU, title_scale);
    int sub_w = text_w(S.subtitle, 1);
    if (sub_w < w - 20) {
        draw_text_centered(g, w / 2 + 1, ty + 56 + 1, S.subtitle, 0x66000000U,
                           1);
        draw_text_centered(g, w / 2, ty + 56, S.subtitle, 0xCCFFFFFFU, 1);
    }
}

static void shell_draw_menu_dropdown(gfx_t *g) {
    if (S.menu_open < 0 || S.menu_open >= SHELL_MENU_COUNT) {
        return;
    }
    int mx, my, mw, mh;
    shell_menu_bounds(g->w, S.menu_open, &mx, &my, &mw, &mh);
    dui_draw_shadow(g, mx, my, mw, mh, 8, 14, 5, 0x66000000U);
    uint32_t bg = S.light_mode ? 0xF5F4F6FAU : 0xF5252528U;
    uint32_t border = S.light_mode ? 0xFFCBD5E1U : 0x2EFFFFFFU;
    uint32_t fg = S.light_mode ? 0xFF1D1D1FU : 0xFFFFFFFFU;
    uint32_t dim = S.light_mode ? 0xFF64748BU : 0x52FFFFFFU;
    uint32_t sep = S.light_mode ? 0x22000000U : 0x24FFFFFFU;
    dui_draw_rrect_fill(g, mx, my, mw, mh, 8, bg);
    dui_draw_rrect_outline(g, mx, my, mw, mh, 8, 1, border);

    shell_menu_item_t items[16];
    int count = shell_menu_items(S.menu_open, items, 16);
    int iy = my + 5;
    for (int i = 0; i < count && i < 16; i++) {
        if (items[i].separator) {
            gfx_fill(g, mx + 10, iy + 4, mw - 20, 1, sep);
            iy += 9;
            continue;
        }
        int hovered = rect_contains(S.mouse_x, S.mouse_y, mx + 5, iy,
                                    mw - 10, 26);
        if (hovered && !items[i].disabled) {
            dui_draw_rrect_fill(g, mx + 5, iy, mw - 10, 26, 5,
                                S.light_mode ? 0x140A84FFU : 0x33FFFFFFU);
        }
        uint32_t col = items[i].disabled ? dim : fg;
        draw_text(g, mx + 28, iy + 5, items[i].label, col, 1);
        if (items[i].shortcut) {
            int sw = text_w(items[i].shortcut, 1);
            draw_text(g, mx + mw - 12 - sw, iy + 5, items[i].shortcut,
                      items[i].disabled ? dim : 0x8CFFFFFFU, 1);
        }
        iy += 26;
    }
}

static void shell_draw_about(gfx_t *g) {
    if (!S.about_open) {
        return;
    }
    int ax, ay;
    shell_about_metrics(g->w, g->h, &ax, &ay);
    int aw = SHELL_ABOUT_W;
    int ah = SHELL_ABOUT_H;
    uint32_t win_bg = 0xF21F2024U;
    uint32_t title_bg = 0xFF292A2FU;
    uint32_t border = 0x33FFFFFFU;
    uint32_t text = 0xFFF5F6F8U;
    uint32_t text2 = 0xFFA9AFBCU;
    uint32_t muted = 0xFF7E8593U;

    dui_draw_shadow(g, ax, ay, aw, ah, 14, 30, 12, 0x99000000U);
    dui_draw_rrect_fill(g, ax, ay, aw, ah, 14, win_bg);
    dui_draw_rrect_fill(g, ax, ay, aw, 38, 14, title_bg);
    gfx_fill(g, ax, ay + 37, aw, 1, 0x22FFFFFFU);
    dui_draw_rrect_outline(g, ax, ay, aw, ah, 14, 1, border);

    /* Traffic lights: close, minimize, maximize. */
    uint32_t lights[3] = {0xFFFF5F57U, 0xFFFEBC2EU, 0xFF28C840U};
    for (int i = 0; i < 3; i++) {
        int lx = ax + 20 + i * 20;
        int ly = ay + 19;
        dui_draw_circle_fill(g, lx, ly, 6, lights[i]);
        dui_draw_circle_fill(g, lx - 2, ly - 2, 2, 0x33FFFFFFU);
    }
    int tw = text_w("About EwokOS", 1);
    draw_text(g, ax + (aw - tw) / 2, ay + 11, "About EwokOS", text, 1);

    /* Hero emblem. */
    int cx = ax + aw / 2;
    int ey = ay + 38 + 18;
    dui_draw_rrect_fill(g, cx - 26, ey, 52, 52, 13, 0xFF2B2D33U);
    dui_draw_rrect_outline(g, cx - 26, ey, 52, 52, 13, 1, 0x44FFFFFFU);
    for (int a = 0; a < 6; a++) {
        static const int dx[6] = {0, 9, 9, 0, -9, -9};
        static const int dy[6] = {-11, -6, 6, 11, 6, -6};
        int ax0 = cx + dx[a];
        int ay0 = ey + 26 + dy[a];
        int bx = cx + dx[(a + 1) % 6];
        int by = ey + 26 + dy[(a + 1) % 6];
        int steps = 10;
        for (int s = 0; s <= steps; s++) {
            gfx_fill(g, ax0 + (bx - ax0) * s / steps,
                     ay0 + (by - ay0) * s / steps, 2, 2, text2);
        }
    }
    gfx_fill(g, cx - 5, ey + 21, 11, 2, text);
    gfx_fill(g, cx - 5, ey + 26, 8, 2, text);
    gfx_fill(g, cx - 5, ey + 31, 11, 2, text);
    gfx_fill(g, cx - 5, ey + 21, 2, 12, text);
    gfx_fill(g, cx + 4, ey + 27, 3, 3, 0xFF38BDF8U);

    draw_text_centered(g, cx, ey + 62, "EwokOS", text, 2);
    draw_text_centered(g, cx, ey + 92,
                       "Desktop Environment - Version 1.3 (WebAssembly)",
                       text2, 1);

    int card_x = ax + 24;
    int card_y = ey + 116;
    int card_w = aw - 48;
    int card_h = 8 * 24 + 12;
    dui_draw_rrect_fill(g, card_x, card_y, card_w, card_h, 10, 0xCC16171BU);
    dui_draw_rrect_outline(g, card_x, card_y, card_w, card_h, 10, 1,
                           0x22FFFFFFU);
    char disp_text[64];
    oa_snprintf(disp_text, sizeof(disp_text), "%d x %d px (Standard)",
                g->w, g->h);
    char safe_text[64];
    oa_snprintf(safe_text, sizeof(safe_text), "%d x %d pt", g->w, g->h);
    static const char *labels[8] = {
        "Operating System", "Architecture", "Compositor", "UI Runtime",
        "Display", "Safe Area", "Windows", "Appearance",
    };
    char values[8][64];
    shell_copy(values[0], sizeof(values[0]),
               "EwokOS Microkernel (POSIX-like)");
    shell_copy(values[1], sizeof(values[1]), "WebAssembly / wasm32 (OS-Anything)");
    shell_copy(values[2], sizeof(values[2]),
               "ewokos-desktop - Desk Protocol v1.3");
    shell_copy(values[3], sizeof(values[3]), "OS-Anything wasm runtime");
    shell_copy(values[4], sizeof(values[4]), disp_text);
    shell_copy(values[5], sizeof(values[5]), safe_text);
    shell_copy(values[6], sizeof(values[6]),
               S.about_open ? "Desktop Shell active" : "Desktop Shell active");
    char appearance[64];
    oa_snprintf(appearance, sizeof(appearance), "%s - %s",
                S.light_mode ? "Apple Light" : "EwokOS Dark",
                dui_font_name(dui_font_role(DUI_FONT_ROLE_UI)));
    shell_copy(values[7], sizeof(values[7]), appearance);
    for (int i = 0; i < 8; i++) {
        int ry = card_y + 6 + i * 24;
        int label_w = 112;
        int lw = text_w(labels[i], 1);
        draw_text(g, card_x + 14 + label_w - lw + 8, ry + 4, labels[i],
                  text2, 1);
        draw_text(g, card_x + 14 + label_w + 18, ry + 4, values[i], text, 1);
        if (i != 7) {
            gfx_fill(g, card_x + 14, ry + 23, card_w - 28, 1, 0x18FFFFFFU);
        }
    }
    draw_text_centered(g, cx, ay + ah - 30,
                       "(c) 2026 EwokOS Desktop Project - Open Source", muted,
                       1);
}

static void shell_draw_cc(gfx_t *g) {
    if (!S.cc_open) {
        return;
    }
    int x, y, w, h;
    shell_cc_metrics(g->w, &x, &y, &w, &h);
    uint32_t panel_bg = S.light_mode ? 0xE0F0F4FAU : 0xE01E222CU;
    uint32_t panel_border = S.light_mode ? 0x220F172AU : 0x2BFFFFFFU;
    uint32_t card_bg = S.light_mode ? 0xC7FFFFFFU : 0x1FFFFFFFU;
    uint32_t fg = S.light_mode ? 0xFF0F172AU : 0xFFFFFFFFU;
    uint32_t muted = S.light_mode ? 0x8F0F172AU : 0x99FFFFFFU;
    uint32_t track = S.light_mode ? 0x1F0F172AU : 0x29FFFFFFU;
    dui_draw_shadow(g, x, y, w, h, 20, 24, 8, 0x77000000U);
    dui_draw_rrect_fill(g, x, y, w, h, 20, panel_bg);
    dui_draw_rrect_outline(g, x, y, w, h, 20, 1, panel_border);

    int ix = x + 12;
    int iy = y + 12;
    int iw = w - 24;
    int left_w = (iw - 10) / 2;
    int top_h = 126;
    dui_draw_rrect_fill(g, ix, iy, left_w, top_h, 15, card_bg);
    /* connectivity rows */
    static const char *conn[3] = {"Wi-Fi", "Bluetooth", "AirDrop"};
    const char *subs[3] = {
        S.wifi_on ? "EwokNet-5G" : "Off",
        S.bt_on ? "On" : "Off",
        S.airdrop_on ? "Contacts Only" : "Off",
    };
    int on[3] = {S.wifi_on, S.bt_on, S.airdrop_on};
    for (int i = 0; i < 3; i++) {
        int cy = iy + 18 + i * 42;
        dui_draw_circle_fill(g, ix + 18, cy, 11,
                             on[i] ? C_ACCENT : track);
        if (i == 0) {
            for (int k = 0; k < 3; k++) {
                gfx_fill(g, ix + 12 + k * 2, cy - 5 + k * 3, 12 - k * 4, 2,
                         on[i] ? 0xFFFFFFFFU : fg);
            }
        } else if (i == 1) {
            gfx_fill(g, ix + 16, cy - 5, 2, 10,
                     on[i] ? 0xFFFFFFFFU : fg);
            gfx_fill(g, ix + 14, cy - 3, 6, 2, on[i] ? 0xFFFFFFFFU : fg);
            gfx_fill(g, ix + 14, cy + 1, 6, 2, on[i] ? 0xFFFFFFFFU : fg);
        } else {
            dui_draw_circle_fill(g, ix + 18, cy, 3,
                                 on[i] ? 0xFFFFFFFFU : fg);
            gfx_fill(g, ix + 10, cy - 6, 2, 2, on[i] ? 0xFFFFFFFFU : fg);
            gfx_fill(g, ix + 24, cy - 6, 2, 2, on[i] ? 0xFFFFFFFFU : fg);
        }
        draw_text_bold(g, ix + 35, cy - 11, conn[i], fg, 1);
        draw_text(g, ix + 35, cy + 5, subs[i], muted, 1);
    }

    int rx = ix + left_w + 10;
    int tile_h = (top_h - 10) / 2;
    dui_draw_rrect_fill(g, rx, iy, left_w, tile_h, 15, card_bg);
    dui_draw_circle_fill(g, rx + 18, iy + 18, 11,
                         S.keyboard_on ? C_ACCENT : track);
    draw_text_bold(g, rx + 35, iy + 8, "Keyboard", fg, 1);
    draw_text(g, rx + 35, iy + 24, S.keyboard_on ? "On" : "Off", muted, 1);
    dui_draw_rrect_fill(g, rx, iy + tile_h + 10, left_w, tile_h, 15,
                        card_bg);
    dui_draw_circle_fill(g, rx + 18, iy + tile_h + 28, 11,
                         S.light_mode ? C_ACCENT : track);
    draw_text_bold(g, rx + 35, iy + tile_h + 18,
                   S.light_mode ? "Light Mode" : "Dark Mode", fg, 1);
    draw_text(g, rx + 35, iy + tile_h + 34, "Appearance", muted, 1);

    /* Brightness card / slider. */
    int row2_y = iy + top_h + 10;
    int row2_h = 52;
    dui_draw_rrect_fill(g, ix, row2_y, iw, row2_h, 15, card_bg);
    draw_text_bold(g, ix + 12, row2_y + 7, "Display", fg, 1);
    int bar_x = ix + 12;
    int bar_y = row2_y + 25;
    int bar_w = iw - 24;
    dui_draw_rrect_fill(g, bar_x, bar_y, bar_w, 16, 8, track);
    dui_draw_rrect_fill(g, bar_x, bar_y, bar_w * S.brightness / 100, 16, 8,
                        S.light_mode ? 0xFFFFFFFFU : 0x99FFFFFFU);

    /* Sound card + quick buttons. */
    int row3_y = row2_y + row2_h + 10;
    int row3_h = h - 12 - row3_y;
    int sound_w = 170;
    dui_draw_rrect_fill(g, ix, row3_y, sound_w, row3_h, 15, card_bg);
    draw_text_bold(g, ix + 12, row3_y + 9, "Sound", fg, 1);
    int sbar_y = row3_y + row3_h - 38;
    dui_draw_rrect_fill(g, ix + 12, sbar_y, sound_w - 24, 16, 8, track);
    dui_draw_rrect_fill(g, ix + 12, sbar_y, (sound_w - 24) * S.volume / 100,
                        16, 8, S.light_mode ? 0xFFFFFFFFU : 0x99FFFFFFU);
    int qx = ix + sound_w + 10;
    int qw = (iw - sound_w - 20) / 2;
    dui_draw_rrect_fill(g, qx, row3_y, qw, row3_h, 15, card_bg);
    dui_draw_rrect_fill(g, qx + qw + 10, row3_y, qw, row3_h, 15, card_bg);
    /* Activity pulse glyph and Settings gear. */
    int qcx = qx + qw / 2;
    int qcy = row3_y + row3_h / 2;
    for (int i = 0; i < 14; i++) {
        int v = (i == 4 || i == 9) ? 12 : (i == 6 || i == 7 ? -4 : 0);
        gfx_fill(g, qcx - 14 + i * 2, qcy - v / 2, 2, 2 + (v ? v / 2 : 0),
                 fg);
    }
    int scx = qx + qw + 10 + qw / 2;
    dui_draw_circle_fill(g, scx, qcy, 11, fg);
    dui_draw_circle_fill(g, scx, qcy, 6, card_bg);
    dui_draw_circle_fill(g, scx, qcy, 3, fg);
}

static void shell_draw_dock(gfx_t *g) {
    int dx, dy, dw, dh;
    shell_dock_metrics(g->w, g->h, &dx, &dy, &dw, &dh);
    dui_draw_shadow(g, dx, dy, dw, dh, 18, 22, 7, 0x66000000U);
    uint32_t top = S.light_mode ? 0x9EFFFFFFU : 0xEB15171DU;
    uint32_t bot = S.light_mode ? 0x8EDCE5F2U : 0xEB0B0C10U;
    uint32_t border = S.light_mode ? 0x66FFFFFFU : 0x24FFFFFFU;
    dui_draw_gradient(g, dx, dy, dw, dh, 18, top, bot, 0);
    dui_draw_rrect_outline(g, dx, dy, dw, dh, 18, 1, border);

    int icon = 48;
    int gap = 8;
    int pad = 12;
    int ix = dx + pad;
    int iy = dy + (dh - icon) / 2;
    for (int i = 0; i < S.dock_count; i++) {
        int cx = ix + icon / 2;
        int cy = iy + icon / 2;
        if (S.hover_dock == i) {
            dui_draw_rrect_fill(g, ix - 2, iy - 2, icon + 4, icon + 4, 14,
                                0x22FFFFFFU);
        }
        int oy = (S.pressed_dock == i) ? 1 : 0;
        draw_app_icon(g, S.dock[i].icon, ix, iy + oy, icon);
        if (oa_desk_apps_is_open(S.dock[i].app_id)) {
            dui_draw_circle_fill(g, cx, iy + icon + 6, 2, 0xD9FFFFFFU);
        }
        ix += icon + gap;
    }
    if (S.hover_dock >= 0 && S.hover_dock < S.dock_count) {
        const char *label = S.dock[S.hover_dock].label;
        int tw = text_w(label, 1) + 16;
        if (tw < 44) tw = 44;
        int tx = dx + pad + S.hover_dock * (icon + gap) + icon / 2 - tw / 2;
        if (tx < 4) tx = 4;
        if (tx + tw > g->w - 4) tx = g->w - tw - 4;
        int ty = dy - 28;
        dui_draw_rrect_fill(g, tx, ty, tw, 22, 6, 0xF20B0D11U);
        dui_draw_rrect_outline(g, tx, ty, tw, 22, 6, 1, 0x24FFFFFFU);
        draw_text(g, tx + (tw - text_w(label, 1)) / 2, ty + 3, label,
                  0xFFFFFFFFU, 1);
    }
}

static void shell_draw_toast(gfx_t *g) {
    if (!S.toast[0]) {
        return;
    }
    int tw = text_w(S.toast, 1) + 24;
    int tx = (g->w - tw) / 2;
    int ty = g->h - 118;
    dui_draw_rrect_fill(g, tx, ty, tw, 26, 8, 0xEE0B0D11U);
    dui_draw_rrect_outline(g, tx, ty, tw, 26, 8, 1, 0x44FFFFFFU);
    draw_text(g, tx + 12, ty + 5, S.toast, 0xFFFFFFFFU, 1);
}

static void shell_draw(
    gfx_t *g) {
    shell_draw_desktop(g);
    oa_desk_apps_draw(g, S.light_mode);
    shell_draw_menu_dropdown(g);
    shell_draw_about(g);
    shell_draw_cc(g);
    shell_draw_dock(g);
    shell_draw_menubar(g);
    shell_draw_toast(g);
}

/* ---- interaction --------------------------------------------------------- */

static void shell_set_toast(const char *text) {
    shell_copy(S.toast, sizeof(S.toast), text);
    S.toast_frames = 1;
}

static int shell_dock_hit(int x, int y) {
    int dx, dy, dw, dh;
    shell_dock_metrics(S.width, S.height, &dx, &dy, &dw, &dh);
    (void)dw;
    int icon = 48;
    int gap = 8;
    int pad = 12;
    int ix = dx + pad;
    int iy = dy + (dh - icon) / 2;
    for (int i = 0; i < S.dock_count; i++) {
        if (rect_contains(x, y, ix, iy, icon, icon)) {
            return i;
        }
        ix += icon + gap;
    }
    return -1;
}

static int shell_menubar_hit(int x, int y) {
    if (y < 0 || y >= SHELL_MENU_H) {
        return -2;
    }
    for (int i = 0; i < SHELL_MENU_COUNT; i++) {
        if (x >= g_menu_x0[i] && x <= g_menu_x1[i]) {
            return i;
        }
    }
    /* Control Center icon at top right. */
    int rx = S.width - 12;
    char clock_text[48];
    /* approximate right cluster: clock width ~ 144 + icons ~ 100 */
    int cc_x0 = rx - 150 - 100;
    if (x >= cc_x0 && x <= rx) {
        return -3;
    }
    return -1;
}

static void shell_open_app_by_id(const char *id, const char *fallback_label,
                                 const char *fallback_icon) {
    const char *label = fallback_label;
    const char *icon = fallback_icon;
    for (int i = 0; i < S.dock_count; i++) {
        if (icon_is(S.dock[i].id, id) || icon_is(S.dock[i].app_id, id)) {
            label = S.dock[i].label;
            icon = S.dock[i].icon;
            break;
        }
    }
    oa_desk_apps_open(id, label, icon, S.width, S.height);
}

static void shell_handle_action(int action) {
    switch (action) {
    case ACT_ABOUT:
        S.about_open = 1;
        S.about_x = (S.width - SHELL_ABOUT_W) / 2;
        S.about_y = (S.height - SHELL_ABOUT_H) / 2;
        S.menu_open = -1;
        break;
    case ACT_SETTINGS:
        shell_open_app_by_id("settings", "Settings", "settings");
        S.menu_open = -1;
        break;
    case ACT_TASKMGR:
        shell_open_app_by_id("taskmgr", "Task Manager", "taskmgr");
        S.menu_open = -1;
        break;
    case ACT_FINDER:
        shell_open_app_by_id("finder", "Finder", "finder");
        S.menu_open = -1;
        break;
    case ACT_QUIT:
        S.menu_open = -1;
        S.about_open = 0;
        S.cc_open = 0;
        oa_desk_apps_close_all();
        shell_set_toast("EwokOS desktop web session");
        break;
    case ACT_TOGGLE_THEME:
        S.light_mode = !S.light_mode;
        S.menu_open = -1;
        break;
    default:
        break;
    }
}

static int shell_handle_cc_click(int x, int y) {
    int cx, cy, cw, ch;
    shell_cc_metrics(S.width, &cx, &cy, &cw, &ch);
    if (!S.cc_open || !rect_contains(x, y, cx, cy, cw, ch)) {
        return 0;
    }
    int ix = cx + 12;
    int iy = cy + 12;
    int iw = cw - 24;
    int left_w = (iw - 10) / 2;
    int top_h = 126;
    if (rect_contains(x, y, ix, iy, left_w, top_h)) {
        int row = (y - (iy + 8)) / 42;
        if (row < 0) row = 0;
        if (row > 2) row = 2;
        if (row == 0) S.wifi_on = !S.wifi_on;
        else if (row == 1) S.bt_on = !S.bt_on;
        else S.airdrop_on = !S.airdrop_on;
        return 1;
    }
    int rx = ix + left_w + 10;
    int tile_h = (top_h - 10) / 2;
    if (rect_contains(x, y, rx, iy, left_w, tile_h)) {
        S.keyboard_on = !S.keyboard_on;
        shell_set_toast(S.keyboard_on ? "Virtual Keyboard on"
                                      : "Virtual Keyboard off");
        return 1;
    }
    if (rect_contains(x, y, rx, iy + tile_h + 10, left_w, tile_h)) {
        S.light_mode = !S.light_mode;
        return 1;
    }
    int row2_y = iy + top_h + 10;
    if (rect_contains(x, y, ix, row2_y, iw, 52)) {
        int bar_x = ix + 12;
        int bar_w = iw - 24;
        int pct = (x - bar_x) * 100 / (bar_w > 0 ? bar_w : 1);
        if (pct < 5) pct = 5;
        if (pct > 100) pct = 100;
        S.brightness = pct;
        return 1;
    }
    int row3_y = row2_y + 62;
    int sound_w = 170;
    if (rect_contains(x, y, ix, row3_y, sound_w, ch - 12 - row3_y + cy)) {
        int bar_x = ix + 12;
        int bar_w = sound_w - 24;
        int pct = (x - bar_x) * 100 / (bar_w > 0 ? bar_w : 1);
        if (pct < 5) pct = 5;
        if (pct > 100) pct = 100;
        S.volume = pct;
        return 1;
    }
    int qx = ix + sound_w + 10;
    int qw = (iw - sound_w - 20) / 2;
    if (rect_contains(x, y, qx + qw + 10, row3_y, qw, 100)) {
        S.cc_open = 0;
        S.menu_open = -1;
        shell_open_app_by_id("settings", "Settings", "settings");
        return 1;
    }
    if (rect_contains(x, y, qx, row3_y, qw, 100)) {
        S.cc_open = 0;
        S.menu_open = -1;
        shell_open_app_by_id("taskmgr", "Task Manager", "taskmgr");
        return 1;
    }
    return 1;
}

static void shell_click(int x, int y) {
    S.mouse_x = x;
    S.mouse_y = y;
    /* Control Center popup first. */
    if (S.cc_open) {
        if (shell_handle_cc_click(x, y)) {
            return;
        }
        S.cc_open = 0;
    }
    /* Open pull-down menu. */
    if (S.menu_open >= 0) {
        int mx, my, mw, mh;
        shell_menu_bounds(S.width, S.menu_open, &mx, &my, &mw, &mh);
        if (rect_contains(x, y, mx, my, mw, mh)) {
            shell_menu_item_t items[16];
            int count = shell_menu_items(S.menu_open, items, 16);
            int iy = my + 5;
            for (int i = 0; i < count && i < 16; i++) {
                if (items[i].separator) {
                    iy += 9;
                    continue;
                }
                if (rect_contains(x, y, mx + 5, iy, mw - 10, 26)) {
                    if (!items[i].disabled) {
                        shell_handle_action(items[i].action);
                    }
                    return;
                }
                iy += 26;
            }
            return;
        }
    }
    /* Menu bar. */
    if (y >= 0 && y < SHELL_MENU_H) {
        int hit = shell_menubar_hit(x, y);
        if (hit == -3) {
            S.cc_open = !S.cc_open;
            S.menu_open = -1;
            return;
        }
        if (hit >= 0) {
            S.menu_open = (S.menu_open == hit) ? -1 : hit;
            return;
        }
        S.menu_open = -1;
        return;
    }
    /* About window. */
    if (S.about_open) {
        int ax, ay;
        shell_about_metrics(S.width, S.height, &ax, &ay);
        if (rect_contains(x, y, ax, ay, SHELL_ABOUT_W, SHELL_ABOUT_H)) {
            if (rect_contains(x, y, ax + 8, ay + 7, 30, 24)) {
                S.about_open = 0;
                return;
            }
            if (y < ay + 38) {
                S.dragging_about = 1;
                S.drag_dx = x - ax;
                S.drag_dy = y - ay;
            }
            return;
        }
    }
    /* Application windows. */
    if (oa_desk_apps_pointer_down(x, y)) {
        S.menu_open = -1;
        S.pressed_dock = -1;
        return;
    }
    /* Dock. */
    int dock_hit = shell_dock_hit(x, y);
    if (dock_hit >= 0) {
        S.pressed_dock = dock_hit;
        S.selected_dock = dock_hit;
        return;
    }
    S.menu_open = -1;
    S.pressed_dock = -1;
}

int oa_desktop_shell_input(const input_event_t *ev) {
    if (!ev) {
        return 0;
    }
    int x = ev->x;
    int y = ev->y;
    int kind = (int)ev->code;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= S.width) x = S.width - 1;
    if (y >= S.height) y = S.height - 1;
    if (kind == INPUT_WASM_POINTER_MOVE) {
        S.mouse_x = x;
        S.mouse_y = y;
        S.mouse_down = ev->value ? 1 : 0;
        if (S.dragging_about && S.mouse_down) {
            S.about_x = x - S.drag_dx;
            S.about_y = y - S.drag_dy;
        } else {
            (void)oa_desk_apps_pointer_move(x, y, S.mouse_down);
        }
        S.hover_dock = shell_dock_hit(x, y);
        int hit = shell_menubar_hit(x, y);
        S.hover_menu = hit >= 0 ? hit : -1;
        if (S.menu_open >= 0 && hit >= 0 && hit != S.menu_open) {
            S.menu_open = hit;
        }
        return 1;
    }
    if (kind == INPUT_WASM_POINTER_DOWN || ev->value) {
        S.mouse_down = 1;
        S.mouse_x = x;
        S.mouse_y = y;
        shell_click(x, y);
        return 1;
    }
    if (kind == INPUT_WASM_POINTER_UP || !ev->value) {
        S.mouse_down = 0;
        S.dragging_about = 0;
        oa_desk_apps_pointer_up(x, y);
        int dock_hit = shell_dock_hit(x, y);
        if (S.pressed_dock >= 0 && dock_hit == S.pressed_dock) {
            const shell_dock_item_t *item = &S.dock[dock_hit];
            int launched = 0;
            if (oa_host_desktop_launch) {
                launched = oa_host_desktop_launch(item->app_id,
                                                  (int)strlen(item->app_id));
            }
            if (!launched) {
                oa_desk_apps_open(item->app_id, item->label, item->icon,
                                  S.width, S.height);
            }
            char msg[64];
            oa_snprintf(msg, sizeof(msg), "Opened %s", item->label);
            shell_set_toast(msg);
        }
        S.pressed_dock = -1;
        return 1;
    }
    return 0;
}

int oa_desktop_shell_init(const char *config_path, const char *wallpaper_path) {
    if (S.inited) {
        return 0;
    }
    shell_zero(&S, sizeof(S));
    S.menu_open = -1;
    S.hover_dock = -1;
    S.hover_menu = -1;
    S.pressed_dock = -1;
    S.selected_dock = -1;
    S.wifi_on = 1;
    S.bt_on = 1;
    S.airdrop_on = 1;
    S.brightness = 80;
    S.volume = 72;
    S.width = 1280;
    S.height = 800;
    oa_desk_apps_init();
    shell_load_config(config_path);
    (void)shell_load_wallpaper(wallpaper_path, S.width, S.height);
    shell_layout_menubar(S.width);
    S.inited = 1;
    return 0;
}

int oa_desktop_shell_render(oa_desktop_display_t *disp) {
    if (!disp || !disp->gfx.px) {
        return -22;
    }
    S.width = (int)disp->width;
    S.height = (int)disp->height;
    if (!S.inited) {
        (void)oa_desktop_shell_init("/ext2/shell.json", "/ext2/starwars.jpg");
    }
    shell_draw(&disp->gfx);
    if (S.toast_frames > 0) {
        S.toast_frames--;
    }
    return 0;
}

#endif /* __wasm__ */
