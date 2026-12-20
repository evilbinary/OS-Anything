/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * YUI backend for OS-Anything: renders the upstream YUI tree into an XRGB8888
 * framebuffer (memory or a mapped 32bpp display.v1 device) using libuser for
 * tick and display I/O.  Text is rasterized with a small built-in 3x5 font so
 * the port has no TTF/file-system dependency.
 */

#include "yui_backend.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "backend.h"
#include "component_registry.h"
#include "display.h"
#include "libuser.h"
#include "popup_manager.h"
#include "render.h"
#include "yui_font3x5.h"

/* xclient is a runtime component linked through the profile's user_libs.
 * Weak declarations let profiles that keep the original memory/display
 * backends build and run unchanged; the new xserver profiles provide the
 * strong symbols from components/runtime/xclient. */
typedef unsigned int oa_yui_xwin_t;
typedef oa_yui_input_event_t oa_yui_xevent_t;

#if defined(__APPLE__)
/* Mach-O needs weak_import for undefined symbols that may resolve to NULL. */
#define OA_YUI_WEAK __attribute__((weak_import))
#elif defined(__GNUC__)
#define OA_YUI_WEAK __attribute__((weak))
#else
#define OA_YUI_WEAK
#endif
extern int xclient_connect(void) OA_YUI_WEAK;
extern void xclient_disconnect(void) OA_YUI_WEAK;
extern oa_yui_xwin_t xclient_window_create(int x, int y, unsigned int width,
                                           unsigned int height,
                                           const char *title) OA_YUI_WEAK;
extern int xclient_window_destroy(oa_yui_xwin_t win) OA_YUI_WEAK;
extern void *xclient_window_framebuffer(oa_yui_xwin_t win) OA_YUI_WEAK;
extern int xclient_window_present(oa_yui_xwin_t win) OA_YUI_WEAK;
extern int xclient_poll_event(oa_yui_xwin_t win, oa_yui_xevent_t *event)
    OA_YUI_WEAK;

#define OA_YUI_MAX_UPDATE_CALLBACKS 16
#define OA_YUI_EINVAL (-22)
#define OA_YUI_ENOSYS (-95)
#define OA_YUI_EIO (-5)

float yui_density = 1.0f;

static uint32_t *g_fb;
static int g_fb_w;
static int g_fb_h;
static int g_stride; /* pixels per row */
static int g_use_display;
static int g_dev = -1;
static unsigned long g_map_size;
static int g_backend_mode; /* 0 none, 1 memory, 2 display.v1, 3 xclient */
static oa_yui_xwin_t g_xwin;
static Rect g_clip;
static int g_clip_enabled;
static YuiRenderMode g_render_mode = YUI_RENDER_MODE_DIRTY;
static UpdateCallback g_update_callbacks[OA_YUI_MAX_UPDATE_CALLBACKS];
static int g_update_callback_count;
static ResizeCallback g_resize_callback;
static int g_auto_frames = -1;
static int g_exit_code;
static int g_running;
static int g_headless;
static int g_home_quit;
static Layer *g_ui_root;

static int yui_backend_ready(void) {
    return g_fb != NULL && g_fb_w > 0 && g_fb_h > 0 && g_stride > 0;
}

int oa_yui_backend_set_memory(void *pixels, int width, int height,
                              int stride_pixels) {
    if (!pixels || width <= 0 || height <= 0 || stride_pixels < width) {
        return OA_YUI_EINVAL;
    }
    if (g_backend_mode != 0) {
        oa_yui_backend_close();
    }
    g_fb = (uint32_t *)pixels;
    g_fb_w = width;
    g_fb_h = height;
    g_stride = stride_pixels;
    g_use_display = 0;
    g_dev = -1;
    g_backend_mode = 1;
    g_clip_enabled = 0;
    return 0;
}

int oa_yui_backend_open_display(const char *name) {
    int dev = display_open(name);
    if (dev < 0) {
        return dev;
    }
    display_info_t info = {0, 0, 0, 0, 0, 0, 0};
    int rc = display_info(dev, &info);
    if (rc != 0 || info.width == 0 || info.height == 0 || info.pitch == 0 ||
        info.bpp != 32U) {
        display_close(dev);
        return rc < 0 ? rc : OA_YUI_ENOSYS;
    }
    unsigned long map_size = 0;
    void *fb = display_map(dev, &map_size);
    if (!fb) {
        display_close(dev);
        return OA_YUI_ENOSYS;
    }
    g_fb = (uint32_t *)fb;
    g_fb_w = (int)info.width;
    g_fb_h = (int)info.height;
    g_stride = (int)(info.pitch / 4UL);
    if (g_stride < g_fb_w) {
        display_unmap(dev);
        display_close(dev);
        return OA_YUI_ENOSYS;
    }
    g_use_display = 1;
    g_dev = dev;
    g_map_size = map_size;
    g_backend_mode = 2;
    g_clip_enabled = 0;
    return 0;
}

int oa_yui_backend_open_xclient(int width, int height, const char *title) {
    if (width <= 0 || height <= 0) {
        return OA_YUI_EINVAL;
    }
    if (!xclient_connect || !xclient_window_create ||
        !xclient_window_framebuffer || !xclient_window_present ||
        !xclient_window_destroy || !xclient_poll_event) {
        return OA_YUI_ENOSYS;
    }
    if (g_backend_mode != 0) {
        oa_yui_backend_close();
    }
    int rc = xclient_connect();
    if (rc != 0) {
        return rc < 0 ? rc : OA_YUI_ENOSYS;
    }
    oa_yui_xwin_t win = xclient_window_create(40, 40, (unsigned int)width,
                                              (unsigned int)height,
                                              title ? title : "YUI");
    if (win == 0) {
        return OA_YUI_EIO;
    }
    void *fb = xclient_window_framebuffer(win);
    if (!fb) {
        (void)xclient_window_destroy(win);
        return OA_YUI_EIO;
    }
    g_fb = (uint32_t *)fb;
    g_fb_w = width;
    g_fb_h = height;
    g_stride = width;
    g_use_display = 0;
    g_dev = -1;
    g_map_size = 0;
    g_xwin = win;
    g_backend_mode = 3;
    g_clip_enabled = 0;
    return 0;
}

void oa_yui_backend_close(void) {
    if (g_use_display && g_dev >= 0) {
        display_unmap(g_dev);
        display_close(g_dev);
    }
    if (g_backend_mode == 3 && g_xwin != 0) {
        if (xclient_window_destroy) {
            (void)xclient_window_destroy(g_xwin);
        }
        g_xwin = 0;
    }
    g_fb = NULL;
    g_fb_w = 0;
    g_fb_h = 0;
    g_stride = 0;
    g_use_display = 0;
    g_dev = -1;
    g_map_size = 0;
    g_backend_mode = 0;
    g_clip_enabled = 0;
}

int oa_yui_backend_mode(void) {
    return g_backend_mode;
}

int oa_yui_backend_poll_event(oa_yui_input_event_t *out) {
    if (!out || g_backend_mode != 3 || g_xwin == 0) {
        return 0;
    }
    if (!xclient_poll_event) {
        return OA_YUI_ENOSYS;
    }
    oa_yui_xevent_t ev;
    memset(&ev, 0, sizeof(ev));
    int rc = xclient_poll_event(g_xwin, &ev);
    if (rc <= 0) {
        return rc;
    }
    *out = ev;
    return 1;
}

uint32_t oa_yui_backend_checksum(void) {
    if (!yui_backend_ready()) {
        return 0;
    }
    uint32_t hash = 2166136261U;
    for (int y = 0; y < g_fb_h; y++) {
        const unsigned char *row =
            (const unsigned char *)(g_fb + (unsigned long)y * g_stride);
        for (int x = 0; x < g_fb_w * 4; x++) {
            hash ^= row[x];
            hash *= 16777619U;
        }
    }
    return hash;
}

static int write_all(oa_yui_write_fn fn, void *ctx, const void *data,
                     unsigned long len) {
    return fn(data, len, ctx) == 0 ? 0 : OA_YUI_EIO;
}

int oa_yui_backend_screenshot_ppm(oa_yui_write_fn write, void *ctx) {
    if (!yui_backend_ready() || !write) {
        return OA_YUI_EINVAL;
    }
    char header[64];
    int n = snprintf(header, sizeof(header), "P6\n%d %d\n255\n", g_fb_w,
                     g_fb_h);
    if (n <= 0 || n >= (int)sizeof(header)) {
        return OA_YUI_EINVAL;
    }
    int rc = write_all(write, ctx, header, (unsigned long)n);
    if (rc != 0) {
        return rc;
    }
    unsigned char row[3 * 512];
    for (int y = 0; y < g_fb_h; y++) {
        const uint32_t *src = g_fb + (unsigned long)y * g_stride;
        for (int x0 = 0; x0 < g_fb_w; x0 += 512) {
            int count = g_fb_w - x0;
            if (count > 512) {
                count = 512;
            }
            for (int i = 0; i < count; i++) {
                uint32_t px = src[x0 + i];
                row[i * 3 + 0] = (unsigned char)((px >> 16) & 0xffU);
                row[i * 3 + 1] = (unsigned char)((px >> 8) & 0xffU);
                row[i * 3 + 2] = (unsigned char)(px & 0xffU);
            }
            rc = write_all(write, ctx, row, (unsigned long)(count * 3));
            if (rc != 0) {
                return rc;
            }
        }
    }
    return 0;
}

static int compute_clip(const Rect *rect, int *x0, int *y0, int *x1, int *y1) {
    if (!yui_backend_ready() || !rect) {
        return 0;
    }
    *x0 = rect->x;
    *y0 = rect->y;
    *x1 = rect->x + rect->w;
    *y1 = rect->y + rect->h;
    if (*x0 < 0) {
        *x0 = 0;
    }
    if (*y0 < 0) {
        *y0 = 0;
    }
    if (*x1 > g_fb_w) {
        *x1 = g_fb_w;
    }
    if (*y1 > g_fb_h) {
        *y1 = g_fb_h;
    }
    if (g_clip_enabled) {
        if (*x0 < g_clip.x) {
            *x0 = g_clip.x;
        }
        if (*y0 < g_clip.y) {
            *y0 = g_clip.y;
        }
        if (*x1 > g_clip.x + g_clip.w) {
            *x1 = g_clip.x + g_clip.w;
        }
        if (*y1 > g_clip.y + g_clip.h) {
            *y1 = g_clip.y + g_clip.h;
        }
    }
    return *x0 < *x1 && *y0 < *y1;
}

static void blend_pixel(uint32_t *dst, Color color) {
    if (color.a == 0) {
        return;
    }
    if (color.a == 255) {
        *dst = 0xff000000U | ((uint32_t)color.r << 16) |
               ((uint32_t)color.g << 8) | (uint32_t)color.b;
        return;
    }
    uint32_t old = *dst;
    uint32_t dr = (old >> 16) & 0xffU;
    uint32_t dg = (old >> 8) & 0xffU;
    uint32_t db = old & 0xffU;
    uint32_t a = color.a;
    uint32_t inv = 255U - a;
    uint32_t r = ((uint32_t)color.r * a + dr * inv) / 255U;
    uint32_t g = ((uint32_t)color.g * a + dg * inv) / 255U;
    uint32_t b = ((uint32_t)color.b * a + db * inv) / 255U;
    *dst = 0xff000000U | (r << 16) | (g << 8) | b;
}

static void fill_span(int x0, int x1, int y, Color color) {
    if (!yui_backend_ready() || y < 0 || y >= g_fb_h || x0 >= x1) {
        return;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    if (x1 > g_fb_w) {
        x1 = g_fb_w;
    }
    if (g_clip_enabled) {
        int cx0 = g_clip.x;
        int cx1 = g_clip.x + g_clip.w;
        int cy0 = g_clip.y;
        int cy1 = g_clip.y + g_clip.h;
        if (y < cy0 || y >= cy1) {
            return;
        }
        if (x0 < cx0) {
            x0 = cx0;
        }
        if (x1 > cx1) {
            x1 = cx1;
        }
        if (x0 >= x1) {
            return;
        }
    }
    uint32_t *row = g_fb + (unsigned long)y * g_stride;
    for (int x = x0; x < x1; x++) {
        blend_pixel(&row[x], color);
    }
}

static void fb_fill_rect(const Rect *rect, Color color) {
    int x0;
    int y0;
    int x1;
    int y1;
    if (!compute_clip(rect, &x0, &y0, &x1, &y1)) {
        return;
    }
    for (int y = y0; y < y1; y++) {
        fill_span(x0, x1, y, color);
    }
}

static int rounded_inset(int row, int h, int w, int radius) {
    if (radius <= 0) {
        return 0;
    }
    int r = radius;
    if (r * 2 > h) {
        r = h / 2;
    }
    if (r * 2 > w) {
        r = w / 2;
    }
    if (r <= 0) {
        return 0;
    }
    int dy = 0;
    if (row < r) {
        dy = r - row;
    } else if (row >= h - r) {
        dy = row - (h - r) + 1;
    } else {
        return 0;
    }
    int sq = r * r - dy * dy;
    if (sq <= 0) {
        return r;
    }
    int inset = r - (int)sqrtf((float)sq);
    if (inset < 0) {
        inset = 0;
    }
    if (inset > r) {
        inset = r;
    }
    return inset;
}

static void rounded_rect_color(const Rect *rect, Color color, int radius) {
    if (!rect || rect->w <= 0 || rect->h <= 0 || color.a == 0) {
        return;
    }
    if (radius <= 0) {
        fb_fill_rect(rect, color);
        return;
    }
    int x0;
    int y0;
    int x1;
    int y1;
    if (!compute_clip(rect, &x0, &y0, &x1, &y1)) {
        return;
    }
    int inset_left = 0;
    int inset_right = 0;
    for (int y = y0; y < y1; y++) {
        int local = y - rect->y;
        int inset = rounded_inset(local, rect->h, rect->w, radius);
        if (local >= rect->h - radius) {
            inset_right = inset;
        }
        if (local < radius) {
            inset_left = inset;
        } else if (local >= rect->h - radius) {
            inset_left = 0;
        }
        int row_inset = inset;
        if (local < radius || local >= rect->h - radius) {
            row_inset = inset;
        } else {
            row_inset = 0;
        }
        (void)inset_left;
        (void)inset_right;
        int rx0 = rect->x + row_inset;
        int rx1 = rect->x + rect->w - row_inset;
        if (rx0 < x0) {
            rx0 = x0;
        }
        if (rx1 > x1) {
            rx1 = x1;
        }
        fill_span(rx0, rx1, y, color);
    }
}

/* ---- backend.h implementation ------------------------------------------- */

int backend_init(void) {
    yui_component_registry_init();
    yui_components_register_builtin();
    g_update_callback_count = 0;
    g_resize_callback = NULL;
    g_auto_frames = -1;
    g_exit_code = 0;
    g_running = 0;
    g_headless = 0;
    g_home_quit = 0;
    return 0;
}

void backend_quit(void) {
    oa_yui_backend_close();
}

void backend_set_render_mode(YuiRenderMode mode) {
    g_render_mode = mode;
}

YuiRenderMode backend_get_render_mode(void) {
    return g_render_mode;
}

float backend_get_density(void) {
    return yui_density > 0.0f ? yui_density : 1.0f;
}

void backend_set_density(float density) {
    if (density > 0.0f) {
        yui_density = density;
    }
}

int backend_set_volume(int volume) {
    (void)volume;
    return -1;
}

int backend_get_volume(void) {
    return -1;
}

int backend_set_brightness(int brightness) {
    (void)brightness;
    return -1;
}

int backend_get_brightness(void) {
    return -1;
}

int backend_spawn(const char *cmd) {
    (void)cmd;
    return -1;
}

void backend_set_auto_frames(int frames) {
    g_auto_frames = frames;
}

void backend_request_quit(int exit_code) {
    g_exit_code = exit_code;
    g_running = 0;
}

void backend_set_home_quit(int enable) {
    g_home_quit = enable;
}

int backend_get_exit_code(void) {
    return g_exit_code;
}

int backend_should_quit(void) {
    return !g_running;
}

void backend_set_headless(int on) {
    g_headless = on;
}

int backend_is_headless(void) {
    return g_headless;
}

void backend_set_ui_root(Layer *root) {
    g_ui_root = root;
}

void backend_register_update_callback(UpdateCallback callback) {
    if (callback && g_update_callback_count < OA_YUI_MAX_UPDATE_CALLBACKS) {
        g_update_callbacks[g_update_callback_count++] = callback;
    }
}

void backend_set_resize_callback(ResizeCallback callback) {
    g_resize_callback = callback;
}

void backend_get_windowsize(int *width, int *height) {
    if (width) {
        *width = g_fb_w;
    }
    if (height) {
        *height = g_fb_h;
    }
}

void backend_set_windowsize(int width, int height) {
    (void)width;
    (void)height;
}

void backend_set_window_title(char *title) {
    (void)title;
}

void backend_set_resizable(int resizable) {
    (void)resizable;
}

void backend_set_minimum_windowsize(int width, int height) {
    (void)width;
    (void)height;
}

void backend_delay(int delay) {
    (void)delay;
}

Uint32 backend_get_ticks(void) {
    long ms = oa_clock_ms();
    return ms > 0 ? (Uint32)ms : 0U;
}

void backend_get_pointer_state(int *x, int *y) {
    if (x) {
        *x = 0;
    }
    if (y) {
        *y = 0;
    }
}

void backend_render_present(void) {
    if (g_use_display && g_dev >= 0) {
        (void)display_flush(g_dev);
    } else if (g_backend_mode == 3 && g_xwin != 0) {
        __asm__ volatile("dsb sy" ::: "memory");
        if (xclient_window_present) {
            (void)xclient_window_present(g_xwin);
        }
    }
}

void backend_render_clear_color(unsigned char r, unsigned char g,
                                unsigned char b, unsigned char a) {
    Rect full = {0, 0, g_fb_w, g_fb_h};
    Color color = {r, g, b, a};
    int saved = g_clip_enabled;
    g_clip_enabled = 0;
    fb_fill_rect(&full, color);
    g_clip_enabled = saved;
}

void backend_render_fill_rect(Rect *rect, Color color) {
    fb_fill_rect(rect, color);
}

void backend_render_fill_rect_color(Rect *rect, unsigned char r,
                                    unsigned char g, unsigned char b,
                                    unsigned char a) {
    Color color = {r, g, b, a};
    fb_fill_rect(rect, color);
}

void backend_render_rect(Rect *rect, Color color) {
    if (!rect || rect->w <= 0 || rect->h <= 0) {
        return;
    }
    Rect top = {rect->x, rect->y, rect->w, 1};
    Rect bottom = {rect->x, rect->y + rect->h - 1, rect->w, 1};
    Rect left = {rect->x, rect->y, 1, rect->h};
    Rect right = {rect->x + rect->w - 1, rect->y, 1, rect->h};
    fb_fill_rect(&top, color);
    fb_fill_rect(&bottom, color);
    fb_fill_rect(&left, color);
    fb_fill_rect(&right, color);
}

void backend_render_rect_color(Rect *rect, unsigned char r, unsigned char g,
                               unsigned char b, unsigned char a) {
    Color color = {r, g, b, a};
    backend_render_rect(rect, color);
}

void backend_render_rounded_rect(Rect *rect, Color color, int radius) {
    rounded_rect_color(rect, color, radius);
}

void backend_render_rounded_rect_color(Rect *rect, unsigned char r,
                                       unsigned char g, unsigned char b,
                                       unsigned char a, int radius) {
    Color color = {r, g, b, a};
    rounded_rect_color(rect, color, radius);
}

void backend_render_rounded_rect_with_border(Rect *rect, Color bg_color,
                                             int radius, int border_width,
                                             Color border_color) {
    if (!rect || rect->w <= 0 || rect->h <= 0 || border_width <= 0) {
        return;
    }
    rounded_rect_color(rect, border_color, radius);
    Rect inner = *rect;
    inner.x += border_width;
    inner.y += border_width;
    inner.w -= border_width * 2;
    inner.h -= border_width * 2;
    if (inner.w > 0 && inner.h > 0) {
        int r2 = radius - border_width;
        rounded_rect_color(&inner, bg_color, r2 > 0 ? r2 : 0);
    }
}

void backend_render_shadow(const Rect *rect, int radius, int offset_x,
                           int offset_y, int blur, int spread, Color color) {
    (void)blur;
    if (!rect || color.a == 0) {
        return;
    }
    Rect r = *rect;
    r.x += offset_x - spread;
    r.y += offset_y - spread;
    r.w += spread * 2;
    r.h += spread * 2;
    if (r.w > 0 && r.h > 0) {
        rounded_rect_color(&r, color, radius + (spread > 0 ? spread : 0));
    }
}

void backend_render_rounded_gradient(const Rect *rect, int radius, int vertical,
                                     const Color *colors, int count) {
    if (!rect || !colors || count <= 0 || rect->w <= 0 || rect->h <= 0) {
        return;
    }
    if (count == 1 || !vertical) {
        rounded_rect_color(rect, colors[0], radius);
        return;
    }
    Color a = colors[0];
    Color b = colors[count - 1];
    for (int row = 0; row < rect->h; row++) {
        int t = rect->h > 1 ? row * 255 / (rect->h - 1) : 0;
        Color c;
        c.r = (unsigned char)((a.r * (255 - t) + b.r * t) / 255);
        c.g = (unsigned char)((a.g * (255 - t) + b.g * t) / 255);
        c.b = (unsigned char)((a.b * (255 - t) + b.b * t) / 255);
        c.a = (unsigned char)((a.a * (255 - t) + b.a * t) / 255);
        Rect r = {rect->x, rect->y + row, rect->w, 1};
        (void)r;
        int inset = rounded_inset(row, rect->h, rect->w, radius);
        int x0 = rect->x + inset;
        int x1 = rect->x + rect->w - inset;
        int cx0;
        int cy0;
        int cx1;
        int cy1;
        if (compute_clip(rect, &cx0, &cy0, &cx1, &cy1)) {
            int y = rect->y + row;
            if (y >= cy0 && y < cy1) {
                if (x0 < cx0) {
                    x0 = cx0;
                }
                if (x1 > cx1) {
                    x1 = cx1;
                }
                fill_span(x0, x1, y, c);
            }
        }
    }
}

void backend_render_line(int x1, int y1, int x2, int y2, Color color) {
    if (!yui_backend_ready()) {
        return;
    }
    int dx = x2 - x1;
    int dy = y2 - y1;
    int sx = dx < 0 ? -1 : 1;
    int sy = dy < 0 ? -1 : 1;
    int adx = dx < 0 ? -dx : dx;
    int ady = dy < 0 ? -dy : dy;
    int err = adx - ady;
    int x = x1;
    int y = y1;
    for (int guard = 0; guard < 100000; guard++) {
        if (x >= 0 && y >= 0 && x < g_fb_w && y < g_fb_h &&
            (!g_clip_enabled ||
             (x >= g_clip.x && y >= g_clip.y &&
              x < g_clip.x + g_clip.w && y < g_clip.y + g_clip.h))) {
            blend_pixel(&g_fb[(unsigned long)y * g_stride + x], color);
        }
        if (x == x2 && y == y2) {
            break;
        }
        int e2 = 2 * err;
        if (e2 > -ady) {
            err -= ady;
            x += sx;
        }
        if (e2 < adx) {
            err += adx;
            y += sy;
        }
    }
}

void backend_render_arc(int center_x, int center_y, int radius,
                        float start_angle, float end_angle, Color color,
                        int line_width) {
    (void)line_width;
    if (!yui_backend_ready() || radius <= 0) {
        return;
    }
    double start = (double)start_angle;
    double end = (double)end_angle;
    if (end < start) {
        double tmp = start;
        start = end;
        end = tmp;
    }
    if (end - start > 6.283185307179586) {
        end = start + 6.283185307179586;
    }
    double step = 0.08;
    if (radius < 8) {
        step = 0.2;
    }
    int prev_x = center_x + (int)(radius * cos(start));
    int prev_y = center_y + (int)(radius * sin(start));
    for (double a = start + step; a <= end + 0.0001; a += step) {
        int x = center_x + (int)(radius * cos(a));
        int y = center_y + (int)(radius * sin(a));
        backend_render_line(prev_x, prev_y, x, y, color);
        prev_x = x;
        prev_y = y;
    }
}

void backend_render_backdrop_filter(Rect *rect, int blur_radius,
                                    float saturation, float brightness) {
    (void)rect;
    (void)blur_radius;
    (void)saturation;
    (void)brightness;
}

void backend_render_bezier_cubic(int x0, int y0, int cx1, int cy1, int cx2,
                                 int cy2, int x1, int y1, Color color,
                                 int width) {
    (void)width;
    int prev_x = x0;
    int prev_y = y0;
    int segments = 24;
    int dx = x1 - x0;
    int dy = y1 - y0;
    int dist = (int)sqrtf((float)(dx * dx + dy * dy));
    if (dist > 120) {
        segments = 48;
    }
    for (int i = 1; i <= segments; i++) {
        float t = (float)i / (float)segments;
        float u = 1.0f - t;
        float x = u * u * u * x0 + 3.0f * u * u * t * cx1 +
                  3.0f * u * t * t * cx2 + t * t * t * x1;
        float y = u * u * u * y0 + 3.0f * u * u * t * cy1 +
                  3.0f * u * t * t * cy2 + t * t * t * y1;
        int ix = (int)(x + 0.5f);
        int iy = (int)(y + 0.5f);
        backend_render_line(prev_x, prev_y, ix, iy, color);
        prev_x = ix;
        prev_y = iy;
    }
}

void backend_render_get_clip_rect(Rect *prev_clip) {
    if (!prev_clip) {
        return;
    }
    if (g_clip_enabled) {
        *prev_clip = g_clip;
        return;
    }
    prev_clip->x = 0;
    prev_clip->y = 0;
    prev_clip->w = g_fb_w;
    prev_clip->h = g_fb_h;
}

void backend_render_set_clip_rect(Rect *clip) {
    if (!clip || clip->w <= 0 || clip->h <= 0) {
        g_clip_enabled = 0;
        return;
    }
    g_clip = *clip;
    g_clip_enabled = 1;
}

Texture *backend_load_texture(char *path) {
    (void)path;
    return NULL;
}

Texture *backend_load_texture_from_base64(const char *base64_data,
                                          size_t data_len) {
    (void)base64_data;
    (void)data_len;
    return NULL;
}

DFont *backend_load_font(char *font_path, int size) {
    (void)font_path;
    DFont *font = (DFont *)malloc(sizeof(DFont));
    if (!font) {
        return NULL;
    }
    font->size = size > 0 ? size : 16;
    font->priv = NULL;
    return font;
}

DFont *backend_load_font_with_weight(char *font_path, int size,
                                     const char *weight) {
    (void)weight;
    return backend_load_font(font_path, size);
}

static int font_scale(const DFont *font) {
    int size = font && font->size > 0 ? font->size : 16;
    int scale = (size + 2) / 6;
    if (scale < 1) {
        scale = 1;
    }
    if (scale > 6) {
        scale = 6;
    }
    return scale;
}

int backend_measure_text_width(DFont *font, const char *text) {
    if (!text || !text[0]) {
        return 0;
    }
    int scale = font_scale(font);
    int len = 0;
    while (text[len]) {
        len++;
    }
    int width = len * 4 * scale - scale;
    int density = (int)backend_get_density();
    if (density < 1) {
        density = 1;
    }
    return width / density;
}

Texture *backend_render_texture(DFont *font, const char *text, Color color) {
    if (!text || !text[0] || color.a == 0) {
        return NULL;
    }
    int scale = font_scale(font);
    int len = 0;
    while (text[len]) {
        len++;
    }
    int w = len * 4 * scale - scale;
    int h = 5 * scale;
    if (w < 1) {
        w = 1;
    }
    unsigned long bytes = (unsigned long)w * (unsigned long)h * 4UL;
    unsigned char *pixels = (unsigned char *)malloc(bytes);
    if (!pixels) {
        return NULL;
    }
    memset(pixels, 0, bytes);
    int cursor_x = 0;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)text[i];
        if (ch == '\n' || ch == '\r' || ch == '\t') {
            ch = ' ';
        }
        const uint8_t *glyph = yui_font3x5_glyph((int)ch);
        for (int row = 0; row < 5; row++) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 3; col++) {
                if (!(bits & (4U >> col))) {
                    continue;
                }
                for (int sy = 0; sy < scale; sy++) {
                    int py = row * scale + sy;
                    for (int sx = 0; sx < scale; sx++) {
                        int px = cursor_x + col * scale + sx;
                        if (px >= w || py >= h) {
                            continue;
                        }
                        unsigned long off =
                            ((unsigned long)py * (unsigned long)w +
                             (unsigned long)px) *
                            4UL;
                        pixels[off + 0] = color.r;
                        pixels[off + 1] = color.g;
                        pixels[off + 2] = color.b;
                        pixels[off + 3] = color.a;
                    }
                }
            }
        }
        cursor_x += 4 * scale;
    }
    Texture *tex = (Texture *)malloc(sizeof(Texture));
    if (!tex) {
        free(pixels);
        return NULL;
    }
    tex->w = w;
    tex->h = h;
    tex->priv = pixels;
    return tex;
}

void backend_render_text_destroy(Texture *texture) {
    if (!texture) {
        return;
    }
    if (texture->priv) {
        free(texture->priv);
    }
    free(texture);
}

int backend_query_texture(Texture *texture, Uint32 *format, int *access,
                          int *w, int *h) {
    if (!texture) {
        if (w) {
            *w = 0;
        }
        if (h) {
            *h = 0;
        }
        return -1;
    }
    if (format) {
        *format = 0;
    }
    if (access) {
        *access = 0;
    }
    if (w) {
        *w = texture->w;
    }
    if (h) {
        *h = texture->h;
    }
    return 0;
}

void backend_render_text_copy(Texture *texture, const Rect *srcrect,
                              const Rect *dstrect) {
    if (!texture || !dstrect || !texture->priv || !yui_backend_ready()) {
        return;
    }
    const unsigned char *src = (const unsigned char *)texture->priv;
    int sw = texture->w;
    int sh = texture->h;
    int sx0 = srcrect ? srcrect->x : 0;
    int sy0 = srcrect ? srcrect->y : 0;
    int src_w = srcrect && srcrect->w > 0 ? srcrect->w : sw;
    int src_h = srcrect && srcrect->h > 0 ? srcrect->h : sh;
    int dst_w = dstrect->w > 0 ? dstrect->w : src_w;
    int dst_h = dstrect->h > 0 ? dstrect->h : src_h;
    for (int y = 0; y < dst_h; y++) {
        int dy = dstrect->y + y;
        if (dy < 0 || dy >= g_fb_h) {
            continue;
        }
        if (g_clip_enabled &&
            (dy < g_clip.y || dy >= g_clip.y + g_clip.h)) {
            continue;
        }
        int sy = sy0 + (dst_h > 0 ? y * src_h / dst_h : 0);
        if (sy < 0 || sy >= sh) {
            continue;
        }
        for (int x = 0; x < dst_w; x++) {
            int dx = dstrect->x + x;
            if (dx < 0 || dx >= g_fb_w) {
                continue;
            }
            if (g_clip_enabled &&
                (dx < g_clip.x || dx >= g_clip.x + g_clip.w)) {
                continue;
            }
            int sx = sx0 + (dst_w > 0 ? x * src_w / dst_w : 0);
            if (sx < 0 || sx >= sw) {
                continue;
            }
            unsigned long off =
                ((unsigned long)sy * (unsigned long)sw + (unsigned long)sx) *
                4UL;
            Color c = {src[off + 0], src[off + 1], src[off + 2], src[off + 3]};
            if (c.a == 0) {
                continue;
            }
            blend_pixel(&g_fb[(unsigned long)dy * g_stride + dx], c);
        }
    }
}

void backend_render_texture_tinted(Texture *texture, const Rect *srcrect,
                                   const Rect *dstrect, Color tint) {
    (void)tint;
    backend_render_text_copy(texture, srcrect, dstrect);
}

char *backend_get_clipboard_text(void) {
    return strdup("");
}

void backend_set_clipboard_text(const char *text) {
    (void)text;
}

void backend_start_text_input(void) {}

void backend_stop_text_input(void) {}

void backend_set_text_input_rect(Rect *rect) {
    (void)rect;
}

void backend_set_titlebar_color(Color bg, Color text) {
    (void)bg;
    (void)text;
}

void backend_set_window_icon(const char *path) {
    (void)path;
}

void backend_set_font_fallback_path(const char *path) {
    (void)path;
}

int backend_has_font_fallback(void) {
    return 0;
}

void backend_texture_cache_invalidate(void) {}

void backend_texture_cache_pin(DFont *font, const char *text, Color color) {
    (void)font;
    (void)text;
    (void)color;
}

void backend_texture_cache_warmup(DFont *font, const char **texts, int count,
                                  Color color) {
    (void)font;
    (void)texts;
    (void)count;
    (void)color;
}

int backend_screenshot(const char *path) {
    (void)path;
    return -1;
}

void backend_tick(Layer *ui_root) {
    if (!ui_root) {
        return;
    }
    for (int i = 0; i < g_update_callback_count; i++) {
        if (g_update_callbacks[i]) {
            g_update_callbacks[i]();
        }
    }
    render_layer(ui_root);
    popup_manager_render();
    backend_render_present();
}

void backend_run(Layer *ui_root) {
    g_ui_root = ui_root;
    g_running = 1;
    while (g_running) {
        backend_tick(ui_root);
        if (g_auto_frames >= 0) {
            if (g_auto_frames == 0) {
                g_running = 0;
            } else {
                g_auto_frames--;
            }
        }
    }
}

uint32_t backend_get_caps(void) {
    return 0;
}

uint32_t backend_color_to_pixel(Color c, int color_depth) {
    if (color_depth == 32) {
        return ((uint32_t)c.a << 24) | ((uint32_t)c.r << 16) |
               ((uint32_t)c.g << 8) | (uint32_t)c.b;
    }
    if (color_depth == 16) {
        return (uint32_t)(((c.r >> 3) << 11) | ((c.g >> 2) << 5) | (c.b >> 3));
    }
    return c.r;
}

void backend_clip_push(Rect *clip) {
    (void)clip;
}

void backend_clip_pop(Rect *prev) {
    (void)prev;
}
