/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * OS-Anything platform bridge for the upstream Rust NSH runtime.
 *
 * On EwokOS the runtime talks to deskd through `/dev/desk`, shared-memory
 * surfaces and the EwokOS VFS.  On OS-Anything the whole runtime runs inside
 * one EL0 process whose root window is a borderless fullscreen xclient
 * window.  This file implements the same `ewok_*` C ABI locally:
 *
 *   - an in-process compositor (windows, decorations, focus, popups, state)
 *     that composites NSH surfaces into the xclient shared framebuffer;
 *   - translation of xserver mouse/keyboard events into Desk Protocol
 *     pointer/key (USB HID usage + modifiers) events;
 *   - directory listing and wallpaper decoding glue;
 *   - libdui draw-call forwarding used by the Rust renderer.
 *
 * Compartment-specific knowledge of NSH lives in the Rust helper module
 * `osa_platform.rs` (TTF glyph rasterization and image decode).
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "desk/desk.h"
#include "desk/theme.h"
#include "dui/dui_draw.h"
#include "dui/font.h"
#include "dui/theme.h"
#include "gfx.h"
#include "gpu.h"
#include "libuser.h"
#include "mk.h"
#include "oa_config.h"
#include "xclient.h"

#include "desk_compat.h"
#include "fs.h"

/* ---- Rust helper entry points (osa_platform.rs) -------------------------- */

extern uint32_t *osa_nsh_load_bg_scaled(const char *path, int32_t dw,
                                        int32_t dh, int32_t fit_mode);
extern void osa_nsh_free_pixels(uint32_t *px);

/* ---- small helpers ------------------------------------------------------- */

static inline int32_t nsh_min(int32_t a, int32_t b) { return a < b ? a : b; }
static inline int32_t nsh_max(int32_t a, int32_t b) { return a > b ? a : b; }
static inline int32_t nsh_clamp(int32_t v, int32_t lo, int32_t hi) {
    if (lo > hi) return lo;
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Output/UI scale in thousandths (1000 = 1x, 2000 = 2x). */
static uint32_t g_output_scale_x1000 = 1000;

static int32_t nsh_scale_coord(int32_t value) {
    long long n = (long long)value * (long long)g_output_scale_x1000;
    if (n >= 0) return (int32_t)((n + 999) / 1000);
    return (int32_t)(-(((-n) + 999) / 1000));
}

static int32_t nsh_scale_span(int32_t start, int32_t len) {
    if (len <= 0) return len;
    int32_t a = nsh_scale_coord(start);
    int32_t b = nsh_scale_coord(start + len);
    return b > a ? b - a : 1;
}

static uint32_t nsh_buf_dim(uint32_t logical, uint32_t scale_x1000) {
    if (scale_x1000 < 500u) scale_x1000 = 1000u;
    return (uint32_t)(((unsigned long long)logical *
                       (unsigned long long)scale_x1000 + 999ULL) /
                      1000ULL);
}

static void nsh_copy_str(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t n = 0;
    if (src) {
        while (n + 1 < cap && src[n]) {
            dst[n] = src[n];
            n++;
        }
    }
    dst[n] = 0;
}

/* EwokOS compatible klog/timing helpers. */
extern void mk_sleep(unsigned long ms);

#define NSH_MAX_SURFACES 64
#define NSH_MAX_WINDOWS 64
#define NSH_EVENT_QUEUE 256
#define NSH_MAX_DAMAGE 16

/* ---- flattened ABI structs matching nsh/runtime/src/desk_ffi.rs ---------- */

typedef struct {
    void *handle;
    int32_t id;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t *pixels;
    uint32_t buffer_width;
    uint32_t buffer_height;
} nsh_surface_info_t;

typedef struct {
    int32_t win_id;
    int32_t surface_id;
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint32_t state;
    uint32_t flags;
    uint32_t epoch;
} nsh_win_conf_t;

typedef struct {
    int32_t win_id;
    uint32_t type;
    uint32_t state;
    uint32_t flags;
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint32_t z;
    uint8_t focused;
    uint8_t mapped;
    uint8_t _pad[2];
} nsh_win_info_t;

typedef struct {
    int32_t win_id;
    uint32_t surface_id;
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint32_t state;
    uint32_t flags;
    uint32_t epoch;
    uint32_t display_index;
} nsh_desk_evt_win_configure_t;

typedef struct {
    uint16_t kind;
    uint16_t flags;
    int32_t win_id;
    int32_t i0;
    int32_t i1;
    int32_t i2;
    int32_t i3;
    uint32_t u0;
    uint32_t u1;
    uint32_t u2;
    uint32_t u3;
    uint32_t text_len;
    uint8_t text[64];
} nsh_desk_event_t;

typedef struct {
    uint32_t index;
    uint32_t width;
    uint32_t height;
    uint32_t scale;
    uint32_t refresh_hz;
    uint32_t rotation;
    uint32_t shape_type;
    int32_t shape_radius;
    int32_t safe_x;
    int32_t safe_y;
    int32_t safe_w;
    int32_t safe_h;
} nsh_display_info_t;

typedef struct {
    uint32_t g2d_available;
    uint32_t gpu_version;
    uint32_t clock_hz;
    uint32_t pgl_3d_available;
    uint32_t caps_mask;
    uint32_t max_subsurfaces;
    uint32_t active_subsurfaces;
    uint32_t server_version;
    uint32_t compositor_fps;
} nsh_gpu_info_t;

typedef struct {
    char name[128];
    uint32_t kind;
    uint32_t mode;
    int64_t size;
} nsh_vfs_entry_t;

_Static_assert(sizeof(nsh_desk_event_t) == 108, "event ABI");
_Static_assert(sizeof(nsh_surface_info_t) == 40, "surface ABI");
_Static_assert(sizeof(nsh_win_conf_t) == 36, "win conf ABI");
_Static_assert(sizeof(nsh_win_info_t) == 40, "win info ABI");

/* ---- theme tokens (same layout as native/deskd/deskd.c) ------------------ */

typedef struct {
    int32_t title_h, win_border, win_radius;
    uint32_t title_active_top, title_active_bottom;
    uint32_t title_inactive_top, title_inactive_bottom;
    uint32_t title_highlight, title_hairline;
    uint32_t title_fg_active, title_fg_inactive;
    uint32_t win_border_outer, win_border_inner;
    uint32_t shadow_color;
    int32_t shadow_blur, shadow_dy;
    int32_t shadow_alpha_active, shadow_alpha_inactive;
    uint32_t tl_close, tl_close_ring, tl_min, tl_min_ring;
    uint32_t tl_max, tl_max_ring;
    uint32_t tl_inactive_fill, tl_inactive_ring;
    uint32_t tl_disabled_fill, tl_disabled_ring;
    uint32_t tl_glyph, tl_highlight;
    int32_t tl_d, tl_pitch, tl_pad, tl_hit, tl_hover_pct,
        tl_glyph_alpha_disabled;
    int32_t title_font_px, menubar_h;
    char title_font[24];
} nsh_theme_t;

static nsh_theme_t g_th;
static bool g_theme_ready;
static uint32_t g_theme_hash;

#define TITLE_H (g_th.title_h)
#define WIN_BORDER (g_th.win_border)
#define WIN_RADIUS (g_th.win_radius)

static void nsh_theme_apply_tokens(void) {
    g_th.title_h = dui_theme_px(T_TOK_TITLE_H);
    g_th.win_border = dui_theme_px(T_TOK_WIN_BORDER);
    g_th.win_radius = dui_theme_px(T_TOK_WIN_RADIUS);
    if (g_th.title_h < 20) g_th.title_h = T_TITLE_H;
    if (g_th.win_border < 0) g_th.win_border = T_WIN_BORDER;
    if (g_th.win_radius < 0) g_th.win_radius = T_WIN_RADIUS;
    g_th.title_active_top = dui_theme_color(T_TOK_TITLEBAR_ACTIVE_TOP);
    g_th.title_active_bottom = dui_theme_color(T_TOK_TITLEBAR_ACTIVE_BOTTOM);
    g_th.title_inactive_top = dui_theme_color(T_TOK_TITLEBAR_INACTIVE_TOP);
    g_th.title_inactive_bottom =
        dui_theme_color(T_TOK_TITLEBAR_INACTIVE_BOTTOM);
    g_th.title_highlight = dui_theme_color(T_TOK_TITLEBAR_HIGHLIGHT);
    g_th.title_hairline = dui_theme_color(T_TOK_TITLEBAR_HAIRLINE);
    g_th.title_fg_active = dui_theme_color(T_TOK_TITLE_FG_ACTIVE);
    g_th.title_fg_inactive = dui_theme_color(T_TOK_TITLE_FG_INACTIVE);
    g_th.win_border_outer = dui_theme_color(T_TOK_WIN_BORDER_OUTER);
    g_th.win_border_inner = dui_theme_color(T_TOK_WIN_BORDER_INNER);
    g_th.shadow_color = dui_theme_color(T_TOK_WIN_SHADOW_COLOR);
    g_th.shadow_blur = dui_theme_px(T_TOK_WIN_SHADOW_BLUR);
    g_th.shadow_dy = dui_theme_px(T_TOK_WIN_SHADOW_DY);
    g_th.shadow_alpha_active =
        dui_theme_px(T_TOK_WIN_SHADOW_ACTIVE_ALPHA);
    g_th.shadow_alpha_inactive =
        dui_theme_px(T_TOK_WIN_SHADOW_INACTIVE_ALPHA);
    g_th.tl_close = dui_theme_color(T_TOK_TRAFFIC_CLOSE);
    g_th.tl_close_ring = dui_theme_color(T_TOK_TRAFFIC_CLOSE_RING);
    g_th.tl_min = dui_theme_color(T_TOK_TRAFFIC_MIN);
    g_th.tl_min_ring = dui_theme_color(T_TOK_TRAFFIC_MIN_RING);
    g_th.tl_max = dui_theme_color(T_TOK_TRAFFIC_MAX);
    g_th.tl_max_ring = dui_theme_color(T_TOK_TRAFFIC_MAX_RING);
    g_th.tl_inactive_fill = dui_theme_color(T_TOK_TRAFFIC_INACTIVE);
    g_th.tl_inactive_ring = dui_theme_color(T_TOK_TRAFFIC_INACTIVE_RING);
    g_th.tl_disabled_fill = dui_theme_color(T_TOK_TRAFFIC_DISABLED);
    g_th.tl_disabled_ring = dui_theme_color(T_TOK_TRAFFIC_DISABLED_RING);
    g_th.tl_glyph = dui_theme_color(T_TOK_TRAFFIC_GLYPH);
    g_th.tl_highlight = dui_theme_color(T_TOK_TRAFFIC_HIGHLIGHT);
    g_th.tl_d = dui_theme_px(T_TOK_TRAFFIC_D);
    g_th.tl_pitch = dui_theme_px(T_TOK_TRAFFIC_PITCH);
    g_th.tl_pad = dui_theme_px(T_TOK_TRAFFIC_PAD);
    g_th.tl_hit = dui_theme_px(T_TOK_TRAFFIC_HIT);
    g_th.tl_hover_pct = dui_theme_px(T_TOK_TRAFFIC_HOVER_PCT);
    g_th.tl_glyph_alpha_disabled =
        dui_theme_px(T_TOK_TRAFFIC_GLYPH_DISABLED_ALPHA);
    g_th.title_font_px = dui_theme_px(T_TOK_TEXT_TITLE_PX);
    if (g_th.title_font_px < DUI_FONT_MIN_PX)
        g_th.title_font_px = DUI_FONT_MIN_PX;
    const char *tf = dui_theme_str(T_TOK_FONT_UI, "title");
    nsh_copy_str(g_th.title_font, sizeof(g_th.title_font),
                 tf ? tf : "title");
    g_th.menubar_h = dui_theme_px("--shell-menubar-height");
    if (g_th.menubar_h <= 0) g_th.menubar_h = T_MENUBAR_H;
}

static uint32_t nsh_hash_bytes(const void *data, unsigned long len) {
    const unsigned char *p = (const unsigned char *)data;
    uint32_t h = 2166136261u;
    for (unsigned long i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

static void nsh_theme_reload(bool force) {
    if (!g_theme_ready) {
        g_theme_ready = true;
        dui_font_init();
        dui_theme_load_default();
        nsh_theme_apply_tokens();
        int len = 0;
        char *txt = desk_read_text_file("/etc/desk/theme.json", &len);
        g_theme_hash = txt ? nsh_hash_bytes(txt, (unsigned long)len) : 0;
        if (txt) free(txt);
        return;
    }
    if (!force) {
        int len = 0;
        char *txt = desk_read_text_file("/etc/desk/theme.json", &len);
        uint32_t hash = txt ? nsh_hash_bytes(txt, (unsigned long)len) : 0;
        if (txt) free(txt);
        if (hash == g_theme_hash) return;
        g_theme_hash = hash;
    }
    dui_theme_load_default();
    nsh_theme_apply_tokens();
}

/* ---- window/surface data model ------------------------------------------- */

typedef struct nsh_conn nsh_conn_t;
typedef struct nsh_win nsh_win_t;
typedef struct nsh_surface nsh_surface_t;

struct nsh_surface {
    bool used;
    nsh_conn_t *conn;
    int32_t id;
    uint32_t w, h, stride, flags;
    uint32_t buf_w, buf_h;
    uint32_t *pixels;
    uint64_t phys;
    bool dma;
    uint32_t dma_bytes;
    int32_t bound_win_id;
    bool pending_frame;
    uint32_t pending_frame_id;
};

struct nsh_win {
    bool used;
    nsh_conn_t *conn;
    int32_t id;
    int32_t surface_id;
    uint32_t type;
    uint32_t flags;
    uint32_t state;
    uint32_t prev_state;
    int32_t x, y, w, h;
    int32_t normal_x, normal_y, normal_w, normal_h;
    bool has_normal;
    uint32_t epoch;
    bool mapped;
    bool focused;
    char title[DESK_MAX_TITLE];
    char app_id[DESK_MAX_APP_ID];
    uint32_t cursor_id;
    uint32_t z;
    uint32_t strut_edge;
    int32_t strut_size;
};

typedef struct {
    int32_t x, y, w, h;
} nsh_rect_t;

struct nsh_conn {
    bool used;
    xclient_window_t xwin;
    int xwin_ready;
    uint32_t width, height;
    uint32_t buf_w, buf_h, stride;
    uint32_t scale_x1000;
    uint32_t *fb;
    uint64_t fb_phys;
    int gpu_dev;
    int gpu_comp;
    uint32_t gpu_align;
    uint32_t gpu_flags;
    int gpu_dirty;
    int gpu_logged_fill;
    int gpu_logged_blit;
    int gpu_fail_logged;
    int gpu_retry;
    uint64_t gpu_retry_ms;
    nsh_surface_t surfaces[NSH_MAX_SURFACES];
    nsh_win_t wins[NSH_MAX_WINDOWS];
    int32_t next_surface_id;
    int32_t next_win_id;
    uint32_t next_z;
    uint32_t next_frame_id;

    nsh_desk_event_t events[NSH_EVENT_QUEUE];
    uint32_t ev_head, ev_tail;

    nsh_rect_t damage[NSH_MAX_DAMAGE];
    int ndamage;

    int32_t focus_win_id;
    int32_t ptr_win_id;
    int32_t grab_win_id;
    int32_t press_win_id;
    bool wm_button_down;

    int32_t drag_win_id;
    int32_t drag_dx, drag_dy;
    bool drag_from_max;
    int32_t drag_max_outer_w, drag_max_offx, drag_max_offy;

    int32_t resize_win_id;
    uint32_t resize_edges;
    int32_t resize_start_x, resize_start_y;
    int32_t resize_orig_x, resize_orig_y, resize_orig_w, resize_orig_h;
    uint64_t last_resize_cfg_ms;

    int32_t mouse_x, mouse_y;
    int32_t prev_mouse_x, prev_mouse_y;
    uint32_t buttons;
    uint32_t mods;

    bool subscribed;
    uint32_t sub_filter;
    bool screenshot_pending;
    uint64_t last_screenshot_req_ms;

    int32_t last_title_win_id;
    uint32_t last_title_click_ms;
    int32_t last_title_click_x, last_title_click_y;

    uint64_t last_theme_check_ms;
    uint64_t fps_window_start_ms;
    uint64_t fps_last_present_ms;
    uint32_t fps_frames;
    uint32_t compositor_fps;
    long next_frame_ms;
};

#define NSH_FRAME_MS 16UL
#define NSH_DRAG_FRAME_MS 8UL

static nsh_conn_t *g_conn;

static __attribute__((noinline)) unsigned long long nsh_perf_ns(void) {
#if defined(__aarch64__)
    unsigned long long cnt = 0, freq = 0;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(cnt));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq) {
        return (cnt / freq) * 1000000000ULL +
               ((cnt % freq) * 1000000000ULL) / freq;
    }
#else
    long ms = oa_clock_ms();
    if (ms > 0) return (unsigned long long)ms * 1000000ULL;
#endif
    return 0;
}

static unsigned long long g_perf_poll_ns, g_perf_comp_ns, g_perf_sync_ns;
static unsigned long long g_perf_pres_ns, g_perf_frame_ns, g_perf_chrome_ns;
static unsigned long long g_perf_blit_ns, g_perf_shadow_ns, g_perf_body_ns;
static unsigned long long g_perf_title_ns, g_perf_tl_ns, g_perf_text_ns;
static unsigned long long g_perf_gpu_ns, g_perf_last_log_ns;
static uint32_t g_perf_frames, g_perf_gpu_calls, g_perf_dmg_px;
static uint32_t g_perf_poll_calls, g_perf_poll_events;

static void nsh_perf_log(void) {
    if (g_perf_frames == 0) return;
    unsigned long long now = nsh_perf_ns();
    if (g_perf_frames < 10 && g_perf_last_log_ns != 0 &&
        now - g_perf_last_log_ns < 1000000000ULL) {
        return;
    }
    char line[320];
    uint32_t f = g_perf_frames;
    int n = snprintf(line, sizeof(line),
        "[nsh] perf f=%u avg=%llu poll=%llu comp=%llu sync=%llu pres=%llu "
        "chrome=%llu blit=%llu gpu=%llu/%u dmgpx=%u "
        "shadow=%llu body=%llu title=%llu tl=%llu text=%llu pc=%u pe=%u\n",
        f,
        (g_perf_frame_ns / f) / 1000ULL,
        (g_perf_poll_ns / f) / 1000ULL,
        (g_perf_comp_ns / f) / 1000ULL,
        (g_perf_sync_ns / f) / 1000ULL,
        (g_perf_pres_ns / f) / 1000ULL,
        (g_perf_chrome_ns / f) / 1000ULL,
        (g_perf_blit_ns / f) / 1000ULL,
        (g_perf_gpu_ns / f) / 1000ULL,
        g_perf_gpu_calls,
        g_perf_dmg_px / f,
        (g_perf_shadow_ns / f) / 1000ULL,
        (g_perf_body_ns / f) / 1000ULL,
        (g_perf_title_ns / f) / 1000ULL,
        (g_perf_tl_ns / f) / 1000ULL,
        (g_perf_text_ns / f) / 1000ULL,
        g_perf_poll_calls,
        g_perf_poll_events);
    if (n > 0) oa_write(1, line, (unsigned long)n);
    g_perf_poll_ns = g_perf_comp_ns = g_perf_sync_ns = 0;
    g_perf_pres_ns = g_perf_frame_ns = g_perf_chrome_ns = 0;
    g_perf_blit_ns = g_perf_gpu_ns = 0;
    g_perf_shadow_ns = g_perf_body_ns = g_perf_title_ns = 0;
    g_perf_tl_ns = g_perf_text_ns = 0;
    g_perf_poll_calls = g_perf_poll_events = 0;
    g_perf_frames = 0;
    g_perf_gpu_calls = 0;
    g_perf_dmg_px = 0;
    g_perf_last_log_ns = now;
}

static void nsh_fps_note_present(nsh_conn_t *c, long now_ms) {
    if (!c || now_ms < 0) return;
    uint64_t now = (uint64_t)now_ms;
    if (c->fps_last_present_ms != 0 &&
        now > c->fps_last_present_ms + 1000u) {
        /* Idle gap: discard the stale rate so a wake-up does not alternate
         * between the old value and 0 on the next FPS poll. */
        c->fps_window_start_ms = now;
        c->fps_frames = 1;
        c->compositor_fps = 0;
        c->fps_last_present_ms = now;
        return;
    }
    if (c->fps_window_start_ms == 0) {
        c->fps_window_start_ms = now;
        c->fps_frames = 1;
        c->fps_last_present_ms = now;
        return;
    }
    uint64_t elapsed = now - c->fps_window_start_ms;
    if (elapsed >= 1000u) {
        c->compositor_fps = (uint32_t)(
            ((uint64_t)c->fps_frames * 1000u) / elapsed);
        c->fps_window_start_ms = now;
        c->fps_frames = 1;
    } else {
        c->fps_frames++;
    }
    c->fps_last_present_ms = now;
}

static uint32_t nsh_fps_read(nsh_conn_t *c) {
    if (!c) return 0;
    long now_ms = oa_clock_ms();
    if (now_ms < 0) return c->compositor_fps;
    if (c->fps_last_present_ms == 0 ||
        (uint64_t)now_ms > c->fps_last_present_ms + 1000u) {
        return 0;
    }
    return c->compositor_fps;
}
static gfx_t g_comp_gfx;
static int32_t g_clip_x0, g_clip_y0, g_clip_x1, g_clip_y1;
static int g_in_chrome_render;

#define NSH_GPU_DMA_MAX (16UL * 1024UL * 1024UL)
#define NSH_GPU_RETRY_MS 250u

static void nsh_gpu_log(const char *text) {
    if (!text) return;
    size_t n = 0;
    while (text[n]) n++;
    if (n > 0) oa_write(1, text, (unsigned long)n);
}

static void nsh_gpu_close(nsh_conn_t *c) {
    if (!c) return;
    if (c->gpu_dev >= 0) {
        (void)gpu_close(c->gpu_dev);
        c->gpu_dev = -1;
    }
    c->gpu_comp = 0;
    c->fb_phys = 0;
    c->gpu_dirty = 0;
}

static void nsh_gpu_sync(nsh_conn_t *c);

static void nsh_gpu_fail(nsh_conn_t *c, const char *op, int rc) {
    if (!c) return;
    if (c->gpu_dev >= 0) {
        /* Flush any queued asynchronous ops before falling back to CPU so
         * stale GPU writes cannot land after software composition. */
        (void)gpu_comp_sync(c->gpu_dev);
        (void)gpu_close(c->gpu_dev);
        c->gpu_dev = -1;
    }
    if (!c->gpu_fail_logged) {
        char line[128];
        int n = snprintf(line, sizeof(line),
                         "[nsh] gpu comp %s failed rc=%d; using cpu\n",
                         op ? op : "op", rc);
        if (n > 0) oa_write(1, line, (unsigned long)n);
        c->gpu_fail_logged = 1;
    }
    c->gpu_comp = 0;
    c->fb_phys = 0;
    c->gpu_dirty = 0;
    long now = oa_clock_ms();
    c->gpu_retry_ms = now >= 0 ? (uint64_t)now + NSH_GPU_RETRY_MS : 0;
}

static int nsh_gpu_open_wait(nsh_conn_t *c, int wait_ms) {
    if (!c) return -1;
    c->gpu_dev = -1;
    if (wait_ms < 0) wait_ms = 0;
    if (wait_ms > 10000) wait_ms = 10000;
    int attempts = wait_ms / 25 + 1;
    int dev = -1;
    for (int attempt = 0; attempt < attempts; attempt++) {
        dev = gpu_open("gpu0");
        if (dev >= 0) break;
        if (attempt + 1 < attempts) mk_sleep(25);
    }
    if (dev < 0) {
        if (!c->gpu_fail_logged) {
            nsh_gpu_log("[nsh] gpu comp unavailable; using cpu\n");
            c->gpu_fail_logged = 1;
        }
        return -1;
    }
    gpu_comp_caps_t caps;
    memset(&caps, 0, sizeof(caps));
    if (gpu_comp_caps(dev, &caps) != 0 ||
        (caps.formats & (1U << GPU_FMT_ARGB8888)) == 0 ||
        (caps.flags & (GPU_COMP_FILL | GPU_COMP_COPY | GPU_COMP_SYNC)) !=
            (GPU_COMP_FILL | GPU_COMP_COPY | GPU_COMP_SYNC) ||
        caps.align == 0 || (caps.align & (caps.align - 1U)) != 0) {
        (void)gpu_close(dev);
        if (!c->gpu_fail_logged) {
            nsh_gpu_log("[nsh] gpu comp unsupported; using cpu\n");
            c->gpu_fail_logged = 1;
        }
        return -1;
    }
    c->gpu_dev = dev;
    c->gpu_align = caps.align;
    c->gpu_flags = caps.flags;
    return 0;
}

static int nsh_gpu_open(nsh_conn_t *c) {
    if (!c) return -1;
    int wait_ms = oa_instance_config_get_int(
        "desktop", "config.gpu_wait_ms", -1);
    if (wait_ms < 0) {
        wait_ms = oa_instance_config_get_int("desktop", "gpu_wait_ms", 0);
    }
    return nsh_gpu_open_wait(c, wait_ms);
}

static int nsh_gpu_bind_fb(nsh_conn_t *c) {
    if (!c || c->gpu_dev < 0) return -1;
    uint64_t pa = (uint64_t)xclient_window_phys(c->xwin);
    unsigned int align = c->gpu_align ? c->gpu_align : 1U;
    if (pa == 0 || (pa & (align - 1U)) != 0 || c->stride == 0 ||
        (c->stride & (align - 1U)) != 0 ||
        (uint64_t)c->buf_w * 4ULL > (uint64_t)c->stride ||
        c->buf_w == 0 || c->buf_h == 0 ||
        c->buf_w > GPU_COMP_MAX_DIM || c->buf_h > GPU_COMP_MAX_DIM) {
        if (!c->gpu_fail_logged) {
            nsh_gpu_log("[nsh] gpu comp fb unsupported; using cpu\n");
            c->gpu_fail_logged = 1;
        }
        return -1;
    }
    c->fb_phys = pa;
    c->gpu_comp = 1;
    char line[160];
    int n = snprintf(line, sizeof(line),
                     "[nsh] gpu comp ready pa=0x%llx %ux%u stride=%u align=%u\n",
                     (unsigned long long)pa, c->buf_w, c->buf_h, c->stride,
                     align);
    if (n > 0) oa_write(1, line, (unsigned long)n);
    return 0;
}

static int nsh_gpu_try_recover(nsh_conn_t *c) {
    if (!c || c->gpu_comp || !c->gpu_retry) return 0;
    long now = oa_clock_ms();
    if (now >= 0 && c->gpu_retry_ms != 0 &&
        (uint64_t)now < c->gpu_retry_ms) {
        return 0;
    }
    if (xclient_window_phys(c->xwin) == 0) {
        c->gpu_retry = 0;
        return 0;
    }
    if (nsh_gpu_open_wait(c, 0) != 0) {
        if (now >= 0) c->gpu_retry_ms = (uint64_t)now + NSH_GPU_RETRY_MS;
        return 0;
    }
    if (nsh_gpu_bind_fb(c) != 0) {
        nsh_gpu_close(c);
        if (now >= 0) c->gpu_retry_ms = (uint64_t)now + NSH_GPU_RETRY_MS;
        return 0;
    }
    c->gpu_retry_ms = 0;
    c->gpu_fail_logged = 0;
    c->gpu_logged_fill = 0;
    c->gpu_logged_blit = 0;
    nsh_gpu_log("[nsh] gpu comp recovered\n");
    return 1;
}

static int nsh_gpu_fill_rect(int32_t x, int32_t y, int32_t w, int32_t h,
                             uint32_t color) {
    nsh_conn_t *c = g_conn;
    if (!c || !c->gpu_comp || (c->gpu_flags & GPU_COMP_FILL) == 0 ||
        (color >> 24) != 255U || w <= 0 || h <= 0 || x < 0 || y < 0) {
        return 0;
    }
    if ((uint64_t)x + (uint64_t)w > c->buf_w ||
        (uint64_t)y + (uint64_t)h > c->buf_h) {
        return 0;
    }
    gpu_surface_t dst;
    memset(&dst, 0, sizeof(dst));
    dst.phys = c->fb_phys;
    dst.width = c->buf_w;
    dst.height = c->buf_h;
    dst.stride = c->stride;
    dst.format = GPU_FMT_ARGB8888;
    gpu_rect_t rect;
    rect.x = (unsigned int)x;
    rect.y = (unsigned int)y;
    rect.width = (unsigned int)w;
    rect.height = (unsigned int)h;
    unsigned long long _pt = nsh_perf_ns();
    int rc = gpu_comp_fill(c->gpu_dev, &dst, &rect, color);
    g_perf_gpu_ns += nsh_perf_ns() - _pt;
    g_perf_gpu_calls++;
    if (rc != 0) {
        nsh_gpu_fail(c, "fill", rc);
        return 0;
    }
    c->gpu_dirty = 1;
    if (!c->gpu_logged_fill) {
        c->gpu_logged_fill = 1;
        char line[128];
        int n = snprintf(line, sizeof(line),
                         "[nsh] gpu comp fill active rect=%d,%d %dx%d\n",
                         x, y, w, h);
        if (n > 0) oa_write(1, line, (unsigned long)n);
    }
    return 1;
}

static int nsh_gpu_blit_rect(const nsh_surface_t *s, int32_t sx, int32_t sy,
                             int32_t sw, int32_t sh, int32_t dx, int32_t dy,
                             int32_t dw, int32_t dh, bool alpha) {
    nsh_conn_t *c = g_conn;
    if (!c || !c->gpu_comp || (c->gpu_flags & GPU_COMP_COPY) == 0 || !s ||
        s->phys == 0 || !s->pixels || s->buf_w == 0 || s->buf_h == 0 ||
        sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0 || sx < 0 || sy < 0 ||
        dx < 0 || dy < 0 ||
        (uint64_t)sx + (uint64_t)sw > s->buf_w ||
        (uint64_t)sy + (uint64_t)sh > s->buf_h ||
        (uint64_t)dx + (uint64_t)dw > c->buf_w ||
        (uint64_t)dy + (uint64_t)dh > c->buf_h) {
        return 0;
    }
    gpu_surface_t src;
    memset(&src, 0, sizeof(src));
    src.phys = s->phys;
    src.width = s->buf_w;
    src.height = s->buf_h;
    src.stride = s->stride;
    src.format = GPU_FMT_ARGB8888;
    gpu_surface_t dst;
    memset(&dst, 0, sizeof(dst));
    dst.phys = c->fb_phys;
    dst.width = c->buf_w;
    dst.height = c->buf_h;
    dst.stride = c->stride;
    dst.format = GPU_FMT_ARGB8888;
    gpu_rect_t sr;
    sr.x = (unsigned int)sx;
    sr.y = (unsigned int)sy;
    sr.width = (unsigned int)sw;
    sr.height = (unsigned int)sh;
    gpu_rect_t dr;
    dr.x = (unsigned int)dx;
    dr.y = (unsigned int)dy;
    dr.width = (unsigned int)dw;
    dr.height = (unsigned int)dh;
    unsigned int flags = alpha ? GPU_BLIT_ALPHA : 0U;
    unsigned long long _pt = nsh_perf_ns();
    int rc = gpu_comp_blit(c->gpu_dev, &src, &sr, &dst, &dr, flags);
    g_perf_gpu_ns += nsh_perf_ns() - _pt;
    g_perf_gpu_calls++;
    if (rc != 0) {
        nsh_gpu_fail(c, "blit", rc);
        return 0;
    }
    c->gpu_dirty = 1;
    if (!c->gpu_logged_blit) {
        c->gpu_logged_blit = 1;
        char line[160];
        int n = snprintf(line, sizeof(line),
                         "[nsh] gpu comp blit active src=%d,%d %dx%d "
                         "dst=%d,%d %dx%d alpha=%d\n",
                         sx, sy, sw, sh, dx, dy, dw, dh, alpha ? 1 : 0);
        if (n > 0) oa_write(1, line, (unsigned long)n);
    }
    return 1;
}

static void nsh_gpu_sync(nsh_conn_t *c) {
    if (!c || !c->gpu_comp || !c->gpu_dirty) return;
    c->gpu_dirty = 0;
    if ((c->gpu_flags & GPU_COMP_SYNC) == 0) return;
    int rc = gpu_comp_sync(c->gpu_dev);
    if (rc != 0) {
        nsh_gpu_fail(c, "sync", rc);
    }
}

static void nsh_surface_release(nsh_surface_t *s) {
    if (!s) return;
    if (s->pixels) {
        if (s->dma) {
            (void)mk_unmap_phys((unsigned long)(uintptr_t)s->pixels,
                                (unsigned long)s->dma_bytes);
        } else {
            free(s->pixels);
        }
    }
    s->pixels = NULL;
    s->phys = 0;
    s->dma = false;
    s->dma_bytes = 0;
}

static bool nsh_is_decorated(const nsh_win_t *w) {
    return (w->flags & DESK_WIN_FLAG_DECORATED) != 0 &&
           (w->type == DESK_WIN_TYPE_NORMAL ||
            w->type == DESK_WIN_TYPE_DIALOG);
}

static uint32_t nsh_win_layer(const nsh_win_t *w) {
    switch (w->type) {
        case DESK_WIN_TYPE_DESKTOP: return 0;
        case DESK_WIN_TYPE_NORMAL:
        case DESK_WIN_TYPE_DIALOG: return 1;
        case DESK_WIN_TYPE_PANEL: return 2;
        case DESK_WIN_TYPE_POPUP:
        case DESK_WIN_TYPE_TOOLTIP: return 3;
        case DESK_WIN_TYPE_NOTIFICATION: return 4;
        default: return 1;
    }
}

static nsh_surface_t *nsh_find_surface(int32_t id) {
    if (!g_conn || id <= 0) return NULL;
    for (int i = 0; i < NSH_MAX_SURFACES; i++) {
        nsh_surface_t *s = &g_conn->surfaces[i];
        if (s->used && s->id == id) return s;
    }
    return NULL;
}

static nsh_win_t *nsh_find_win(int32_t id) {
    if (!g_conn || id <= 0) return NULL;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *w = &g_conn->wins[i];
        if (w->used && w->id == id) return w;
    }
    return NULL;
}

static void nsh_win_outer_rect(const nsh_win_t *w, nsh_rect_t *r) {
    if (nsh_is_decorated(w)) {
        r->x = w->x - WIN_BORDER;
        r->y = w->y - TITLE_H;
        r->w = w->w + 2 * WIN_BORDER;
        r->h = w->h + TITLE_H + WIN_BORDER;
    } else {
        r->x = w->x;
        r->y = w->y;
        r->w = w->w;
        r->h = w->h;
    }
}

static void nsh_win_extent(const nsh_win_t *w, nsh_rect_t *r) {
    if (!nsh_is_decorated(w)) {
        r->x = w->x;
        r->y = w->y;
        r->w = w->w;
        r->h = w->h;
        return;
    }
    int32_t blur = g_th.shadow_blur > 0 ? g_th.shadow_blur : 0;
    int32_t dy = g_th.shadow_dy;
    r->x = w->x - WIN_BORDER - blur;
    r->y = w->y - TITLE_H - blur + (dy < 0 ? dy : 0);
    r->w = w->w + 2 * WIN_BORDER + 2 * blur;
    r->h = w->h + TITLE_H + WIN_BORDER + 2 * blur +
           (dy < 0 ? -dy : dy);
}

static bool nsh_rect_contains(const nsh_rect_t *r, int32_t x, int32_t y) {
    return x >= r->x && y >= r->y && x < r->x + r->w &&
           y < r->y + r->h;
}

static bool nsh_rr_contains(const nsh_rect_t *r, int32_t radius, int32_t x,
                            int32_t y) {
    if (!nsh_rect_contains(r, x, y)) return false;
    if (radius <= 0) return true;
    int32_t rad = radius;
    if (rad * 2 > r->w) rad = r->w / 2;
    if (rad * 2 > r->h) rad = r->h / 2;
    int32_t dx = 0, dy = 0;
    int32_t px2 = 2 * x + 1, py2 = 2 * y + 1;
    int32_t l2 = 2 * r->x + 2 * rad, r2 = 2 * (r->x + r->w - rad);
    int32_t t2 = 2 * r->y + 2 * rad, b2 = 2 * (r->y + r->h - rad);
    if (px2 < l2) dx = l2 - px2;
    else if (px2 > r2) dx = px2 - r2;
    if (py2 < t2) dy = t2 - py2;
    else if (py2 > b2) dy = py2 - b2;
    if (dx == 0 || dy == 0) return true;
    return dx * dx + dy * dy <= (2 * rad) * (2 * rad);
}

/* ---- event queue --------------------------------------------------------- */

static void nsh_push_event(nsh_conn_t *c, const nsh_desk_event_t *ev) {
    if (!c || !ev) return;
    uint32_t next = (c->ev_head + 1u) % NSH_EVENT_QUEUE;
    if (next == c->ev_tail) {
        c->ev_tail = (c->ev_tail + 1u) % NSH_EVENT_QUEUE;
    }
    c->events[c->ev_head] = *ev;
    c->ev_head = next;
}

static bool nsh_pop_event(nsh_conn_t *c, nsh_desk_event_t *out) {
    if (!c || c->ev_tail == c->ev_head) return false;
    if (out) *out = c->events[c->ev_tail];
    c->ev_tail = (c->ev_tail + 1u) % NSH_EVENT_QUEUE;
    return true;
}

static void nsh_win_info_changed(nsh_conn_t *c) {
    if (!c || !c->subscribed) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_WIN_INFO;
    ev.u0 = DESK_WIN_INFO_CHANGED;
    nsh_push_event(c, &ev);
}

/* ---- damage list --------------------------------------------------------- */

static void nsh_damage_add(nsh_conn_t *c, int32_t x, int32_t y, int32_t w,
                           int32_t h) {
    if (!c || c->width == 0 || c->height == 0) return;
    int32_t x0 = nsh_clamp(x, 0, (int32_t)c->width);
    int32_t y0 = nsh_clamp(y, 0, (int32_t)c->height);
    int32_t x1 = nsh_clamp(x + w, 0, (int32_t)c->width);
    int32_t y1 = nsh_clamp(y + h, 0, (int32_t)c->height);
    if (x0 >= x1 || y0 >= y1) return;
    nsh_rect_t nr = {x0, y0, x1 - x0, y1 - y0};
    if (nr.x == 0 && nr.y == 0 && nr.w == (int32_t)c->width &&
        nr.h == (int32_t)c->height) {
        c->damage[0] = nr;
        c->ndamage = 1;
        return;
    }
    for (int i = 0; i < c->ndamage; i++) {
        nsh_rect_t *r = &c->damage[i];
        int32_t ax0 = nsh_max(r->x, nr.x);
        int32_t ay0 = nsh_max(r->y, nr.y);
        int32_t ax1 = nsh_min(r->x + r->w, nr.x + nr.w);
        int32_t ay1 = nsh_min(r->y + r->h, nr.y + nr.h);
        if (ax0 <= ax1 && ay0 <= ay1) {
            int32_t nx0 = nsh_min(r->x, nr.x);
            int32_t ny0 = nsh_min(r->y, nr.y);
            int32_t nx1 = nsh_max(r->x + r->w, nr.x + nr.w);
            int32_t ny1 = nsh_max(r->y + r->h, nr.y + nr.h);
            r->x = nx0;
            r->y = ny0;
            r->w = nx1 - nx0;
            r->h = ny1 - ny0;
            for (int j = i + 1; j < c->ndamage;) {
                nsh_rect_t *o = &c->damage[j];
                if (nsh_max(r->x, o->x) <= nsh_min(r->x + r->w, o->x + o->w) &&
                    nsh_max(r->y, o->y) <= nsh_min(r->y + r->h, o->y + o->h)) {
                    int32_t ox1 = nsh_max(r->x + r->w, o->x + o->w);
                    int32_t oy1 = nsh_max(r->y + r->h, o->y + o->h);
                    r->x = nsh_min(r->x, o->x);
                    r->y = nsh_min(r->y, o->y);
                    r->w = ox1 - r->x;
                    r->h = oy1 - r->y;
                    c->damage[j] = c->damage[c->ndamage - 1];
                    c->ndamage--;
                } else {
                    j++;
                }
            }
            return;
        }
    }
    if (c->ndamage < NSH_MAX_DAMAGE) {
        c->damage[c->ndamage++] = nr;
    } else {
        int32_t bx0 = nr.x, by0 = nr.y;
        int32_t bx1 = nr.x + nr.w, by1 = nr.y + nr.h;
        for (int i = 0; i < c->ndamage; i++) {
            bx0 = nsh_min(bx0, c->damage[i].x);
            by0 = nsh_min(by0, c->damage[i].y);
            bx1 = nsh_max(bx1, c->damage[i].x + c->damage[i].w);
            by1 = nsh_max(by1, c->damage[i].y + c->damage[i].h);
        }
        c->damage[0].x = bx0;
        c->damage[0].y = by0;
        c->damage[0].w = bx1 - bx0;
        c->damage[0].h = by1 - by0;
        c->ndamage = 1;
    }
}

static void nsh_damage_win(nsh_conn_t *c, const nsh_win_t *w) {
    if (!c || !w || !w->used || !w->mapped) return;
    nsh_rect_t r;
    nsh_win_extent(w, &r);
    nsh_damage_add(c, r.x, r.y, r.w, r.h);
}

static void nsh_damage_all(nsh_conn_t *c) {
    if (!c || c->width == 0 || c->height == 0) return;
    c->damage[0].x = 0;
    c->damage[0].y = 0;
    c->damage[0].w = (int32_t)c->width;
    c->damage[0].h = (int32_t)c->height;
    c->ndamage = 1;
}

/* ---- compositor drawing primitives (adapted from native/deskd) ----------- */

static inline float d_abs(float v) { return v < 0.0f ? -v : v; }
static inline float d_min(float a, float b) { return a < b ? a : b; }
static inline float d_max(float a, float b) { return a > b ? a : b; }
static inline float d_clamp(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float d_sdf(float px, float py, float x, float y, float w, float h,
                   float r) {
    float hw = w * 0.5f, hh = h * 0.5f;
    float cx = x + hw, cy = y + hh;
    float rr = d_min(r, d_min(hw, hh));
    float qx = d_abs(px - cx) - (hw - rr);
    float qy = d_abs(py - cy) - (hh - rr);
    float ox = d_max(qx, 0.0f), oy = d_max(qy, 0.0f);
    float outside = __builtin_sqrtf(ox * ox + oy * oy);
    float inside = d_min(d_max(qx, qy), 0.0f);
    return outside + inside - rr;
}

static inline uint32_t d_blend(uint32_t dst, uint32_t src) {
    uint32_t sa = src >> 24;
    if (sa == 0u) return dst;
    uint32_t da = dst >> 24;
    if (sa == 255u) return src | 0xFF000000u;
    uint32_t inv = 255u - sa;
    uint32_t out_a = sa + da * inv / 255u;
    if (out_a == 0u) return 0u;
    uint32_t sr = (src >> 16) & 0xFFu, sg = (src >> 8) & 0xFFu,
             sb = src & 0xFFu;
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu,
             db = dst & 0xFFu;
    uint32_t dw = da * inv / 255u;
    uint32_t r = (sr * sa + dr * dw) / out_a;
    uint32_t g = (sg * sa + dg * dw) / out_a;
    uint32_t b = (sb * sa + db * dw) / out_a;
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    if (out_a > 255u) out_a = 255u;
    return (out_a << 24) | (r << 16) | (g << 8) | b;
}

static void set_clip(int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    g_clip_x0 = x0;
    g_clip_y0 = y0;
    g_clip_x1 = x1;
    g_clip_y1 = y1;
    int32_t px0 = nsh_scale_coord(x0);
    int32_t py0 = nsh_scale_coord(y0);
    int32_t px1 = nsh_scale_coord(x1);
    int32_t py1 = nsh_scale_coord(y1);
    dui_draw_set_clip(px0, py0, px1 - px0, py1 - py0);
}

static bool clip_touches(int32_t x, int32_t y, int32_t w, int32_t h) {
    return x < g_clip_x1 && x + w > g_clip_x0 && y < g_clip_y1 &&
           y + h > g_clip_y0;
}

static void fill_clipped(int32_t x, int32_t y, int32_t w, int32_t h,
                         uint32_t color) {
    if (!g_comp_gfx.px || w <= 0 || h <= 0) return;
    int32_t x0 = nsh_max(x, g_clip_x0), y0 = nsh_max(y, g_clip_y0);
    int32_t x1 = nsh_min(x + w, g_clip_x1), y1 = nsh_min(y + h, g_clip_y1);
    if (x0 >= x1 || y0 >= y1) return;
    int32_t px0 = nsh_scale_coord(x0), py0 = nsh_scale_coord(y0);
    int32_t px1 = nsh_scale_coord(x1), py1 = nsh_scale_coord(y1);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (int32_t)g_comp_gfx.w) px1 = (int32_t)g_comp_gfx.w;
    if (py1 > (int32_t)g_comp_gfx.h) py1 = (int32_t)g_comp_gfx.h;
    if (px0 >= px1 || py0 >= py1) return;
    if (!g_in_chrome_render && (color >> 24) == 255u &&
        (uint64_t)(px1 - px0) * (uint64_t)(py1 - py0) >= 1024ULL &&
        nsh_gpu_fill_rect(px0, py0, px1 - px0, py1 - py0, color)) {
        return;
    }
    if (!g_in_chrome_render) {
        nsh_gpu_sync(g_conn);
    }
    if ((color >> 24) == 255u) {
        for (int32_t py = py0; py < py1; py++) {
            uint32_t *row =
                g_comp_gfx.px + (uint32_t)py * g_comp_gfx.stride_px + px0;
            for (int32_t px = 0; px < px1 - px0; px++) row[px] = color;
        }
    } else {
        for (int32_t py = py0; py < py1; py++) {
            uint32_t *row =
                g_comp_gfx.px + (uint32_t)py * g_comp_gfx.stride_px;
            for (int32_t px = px0; px < px1; px++)
                row[px] = d_blend(row[px], color);
        }
    }
}

static void comp_fill_cell(int32_t x, int32_t y, uint32_t color) {
    if (!g_comp_gfx.px || x < g_clip_x0 || y < g_clip_y0 || x >= g_clip_x1 ||
        y >= g_clip_y1)
        return;
    int32_t px0 = nsh_scale_coord(x), px1 = nsh_scale_coord(x + 1);
    int32_t py0 = nsh_scale_coord(y), py1 = nsh_scale_coord(y + 1);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (int32_t)g_comp_gfx.w) px1 = (int32_t)g_comp_gfx.w;
    if (py1 > (int32_t)g_comp_gfx.h) py1 = (int32_t)g_comp_gfx.h;
    for (int32_t py = py0; py < py1; py++) {
        uint32_t *row = g_comp_gfx.px + (uint32_t)py * g_comp_gfx.stride_px;
        for (int32_t px = px0; px < px1; px++) row[px] = color;
    }
}

static void blend_px(int32_t x, int32_t y, uint32_t color, uint32_t cov256) {
    if (cov256 == 0u || x < g_clip_x0 || y < g_clip_y0 || x >= g_clip_x1 ||
        y >= g_clip_y1)
        return;
    uint32_t a = color >> 24;
    a = (a * cov256) >> 8;
    if (a > 255u) a = 255u;
    uint32_t src = (color & 0x00FFFFFFu) | (a << 24);
    int32_t px0 = nsh_scale_coord(x), px1 = nsh_scale_coord(x + 1);
    int32_t py0 = nsh_scale_coord(y), py1 = nsh_scale_coord(y + 1);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (int32_t)g_comp_gfx.w) px1 = (int32_t)g_comp_gfx.w;
    if (py1 > (int32_t)g_comp_gfx.h) py1 = (int32_t)g_comp_gfx.h;
    if (px0 >= px1 || py0 >= py1) return;
    for (int32_t py = py0; py < py1; py++) {
        uint32_t *row = g_comp_gfx.px + (uint32_t)py * g_comp_gfx.stride_px;
        for (int32_t px = px0; px < px1; px++)
            row[px] = d_blend(row[px], src);
    }
}

static void blend_hline(int32_t x0, int32_t x1, int32_t y, uint32_t color) {
    for (int32_t x = x0; x <= x1; x++) blend_px(x, y, color, 256u);
}

#define NSH_SHADOW_CACHE_SLOTS 2
#define NSH_SHADOW_VA_BASE 0x4A800000UL
#define NSH_SHADOW_VA_STRIDE 0x00C00000UL
#define NSH_SHADOW_MAX_BYTES (12UL * 1024UL * 1024UL)
#define NSH_FRAME_CACHE_SLOTS 4
#define NSH_FRAME_VA_BASE \
    (NSH_SHADOW_VA_BASE + NSH_SHADOW_CACHE_SLOTS * NSH_SHADOW_VA_STRIDE)
#define NSH_FRAME_VA_STRIDE 0x00C00000UL

typedef struct {
    bool used;
    uint32_t last_use;
    int32_t tw, th;
    uint32_t stride;
    uint64_t phys;
    long shm_id;
    unsigned long va;
    int32_t kw, kh, kr, kblur, kdy;
    uint32_t kcolor;
} nsh_shadow_cache_t;

static nsh_shadow_cache_t g_shadow_cache[NSH_SHADOW_CACHE_SLOTS];
static uint32_t g_shadow_use_seq;

static void nsh_shadow_cache_release(nsh_shadow_cache_t *e) {
    if (!e || !e->used) return;
    if (e->shm_id > 0) {
        (void)mk_shm_unmap(e->shm_id, e->va);
        (void)mk_shm_destroy(e->shm_id);
    }
    memset(e, 0, sizeof(*e));
}

static void nsh_shadow_cache_release_all(void) {
    for (int i = 0; i < NSH_SHADOW_CACHE_SLOTS; i++) {
        nsh_shadow_cache_release(&g_shadow_cache[i]);
    }
}

static void nsh_dui_clip_restore(void) {
    int32_t px0 = nsh_scale_coord(g_clip_x0);
    int32_t py0 = nsh_scale_coord(g_clip_y0);
    int32_t px1 = nsh_scale_coord(g_clip_x1);
    int32_t py1 = nsh_scale_coord(g_clip_y1);
    dui_draw_set_clip(px0, py0, px1 - px0, py1 - py0);
}

static nsh_shadow_cache_t *nsh_shadow_cache_get(int32_t pw, int32_t ph,
                                                int32_t pr, int32_t pblur,
                                                int32_t pdy, uint32_t color) {
    for (int i = 0; i < NSH_SHADOW_CACHE_SLOTS; i++) {
        nsh_shadow_cache_t *e = &g_shadow_cache[i];
        if (e->used && e->kw == pw && e->kh == ph && e->kr == pr &&
            e->kblur == pblur && e->kdy == pdy && e->kcolor == color) {
            e->last_use = ++g_shadow_use_seq;
            return e;
        }
    }
    int slot = -1;
    uint32_t oldest = 0xffffffffu;
    for (int i = 0; i < NSH_SHADOW_CACHE_SLOTS; i++) {
        if (!g_shadow_cache[i].used) {
            slot = i;
            break;
        }
        if (g_shadow_cache[i].last_use < oldest) {
            oldest = g_shadow_cache[i].last_use;
            slot = i;
        }
    }
    if (slot < 0) return NULL;
    int32_t tw = pw + 2 * pblur;
    int32_t th = ph + 2 * pblur;
    if (tw <= 0 || th <= 0 || tw > GPU_COMP_MAX_DIM || th > GPU_COMP_MAX_DIM) {
        return NULL;
    }
    uint32_t stride =
        ((uint32_t)tw * 4u + 63u) & ~63u;
    unsigned long bytes =
        (((unsigned long)stride * (unsigned long)th) + 4095UL) & ~4095UL;
    if (bytes == 0 || bytes > NSH_SHADOW_MAX_BYTES) return NULL;
    nsh_shadow_cache_t *e = &g_shadow_cache[slot];
    nsh_shadow_cache_release(e);
    long id = mk_shm_create_flags(bytes, MK_SHM_READ | MK_SHM_WRITE,
                                  MK_SHM_CREATE_CONTIG);
    if (id <= 0) return NULL;
    unsigned long va =
        NSH_SHADOW_VA_BASE + (unsigned long)slot * NSH_SHADOW_VA_STRIDE;
    if (mk_shm_map(id, va, MK_SHM_READ | MK_SHM_WRITE) != 0) {
        (void)mk_shm_destroy(id);
        return NULL;
    }
    long pa = mk_shm_phys(id);
    if (pa <= 0 || ((uint64_t)(unsigned long)pa & 63ULL) != 0) {
        (void)mk_shm_unmap(id, va);
        (void)mk_shm_destroy(id);
        return NULL;
    }
    uint32_t *pixels = (uint32_t *)va;
    memset(pixels, 0, bytes);
    gfx_t sg;
    gfx_init(&sg, pixels, (uint32_t)tw, (uint32_t)th, stride);
    dui_draw_set_clip(0, 0, tw, th);
    dui_draw_shadow_outside_rrect(&sg, pblur, pblur - pdy, pw, ph, pr, pblur,
                                  pdy, color);
    nsh_dui_clip_restore();
    (void)mk_cache_flush(va, bytes);
    memset(e, 0, sizeof(*e));
    e->used = true;
    e->last_use = ++g_shadow_use_seq;
    e->tw = tw;
    e->th = th;
    e->stride = stride;
    e->phys = (uint64_t)(unsigned long)pa;
    e->shm_id = id;
    e->va = va;
    e->kw = pw;
    e->kh = ph;
    e->kr = pr;
    e->kblur = pblur;
    e->kdy = pdy;
    e->kcolor = color;
    return e;
}

static int nsh_shadow_cache_blit(nsh_shadow_cache_t *e, int32_t px, int32_t py) {
    nsh_conn_t *c = g_conn;
    if (!c || !e || !c->gpu_comp || !c->fb) return 0;
    int32_t dx0 = px - e->kblur;
    int32_t dy0 = py - e->kblur + e->kdy;
    int32_t cx0 = nsh_scale_coord(g_clip_x0);
    int32_t cy0 = nsh_scale_coord(g_clip_y0);
    int32_t cx1 = nsh_scale_coord(g_clip_x1);
    int32_t cy1 = nsh_scale_coord(g_clip_y1);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > (int32_t)c->buf_w) cx1 = (int32_t)c->buf_w;
    if (cy1 > (int32_t)c->buf_h) cy1 = (int32_t)c->buf_h;
    int32_t x0 = dx0 > cx0 ? dx0 : cx0;
    int32_t y0 = dy0 > cy0 ? dy0 : cy0;
    int32_t x1 = dx0 + e->tw < cx1 ? dx0 + e->tw : cx1;
    int32_t y1 = dy0 + e->th < cy1 ? dy0 + e->th : cy1;
    if (x0 >= x1 || y0 >= y1) return 1;
    nsh_surface_t view;
    memset(&view, 0, sizeof(view));
    view.used = true;
    view.pixels = (uint32_t *)e->va;
    view.phys = e->phys;
    view.w = (uint32_t)e->tw;
    view.h = (uint32_t)e->th;
    view.buf_w = (uint32_t)e->tw;
    view.buf_h = (uint32_t)e->th;
    view.stride = e->stride;
    return nsh_gpu_blit_rect(&view, x0 - dx0, y0 - dy0, x1 - x0, y1 - y0,
                             x0, y0, x1 - x0, y1 - y0, true);
}

static void comp_draw_shadow_outer(int32_t x, int32_t y, int32_t w,
                                   int32_t h, int32_t r, int32_t blur,
                                   int32_t dy, uint32_t color, int32_t sx,
                                   int32_t sy, int32_t sw, int32_t sh) {
    (void)sx;
    (void)sy;
    (void)sw;
    (void)sh;
    int32_t px = nsh_scale_coord(x), py = nsh_scale_coord(y);
    int32_t pw = nsh_scale_span(x, w), ph = nsh_scale_span(y, h);
    int32_t pr = nsh_scale_coord(r);
    int32_t pblur = nsh_scale_coord(blur);
    int32_t pdy = nsh_scale_coord(y + dy) - py;
    nsh_conn_t *c = g_conn;
    if (!g_in_chrome_render && c && c->gpu_comp &&
        (c->gpu_flags & (GPU_COMP_COPY | GPU_COMP_BLEND)) ==
            (GPU_COMP_COPY | GPU_COMP_BLEND) &&
        pblur > 0 && pw > 0 && ph > 0) {
        nsh_shadow_cache_t *e =
            nsh_shadow_cache_get(pw, ph, pr, pblur, pdy, color);
        if (e && nsh_shadow_cache_blit(e, px, py)) {
            nsh_gpu_sync(c);
            return;
        }
    }
    dui_draw_shadow_outside_rrect(&g_comp_gfx, px, py, pw, ph, pr, pblur, pdy,
                                  color);
}

static void comp_draw_rrect_fill(int32_t x, int32_t y, int32_t w, int32_t h,
                                 int32_t r, uint32_t color) {
    int32_t px = nsh_scale_coord(x), py = nsh_scale_coord(y);
    int32_t pw = nsh_scale_span(x, w), ph = nsh_scale_span(y, h);
    int32_t pr = nsh_scale_coord(r);
    dui_draw_rrect_fill(&g_comp_gfx, px, py, pw, ph, pr, color);
}

static void comp_draw_rrect_outline(int32_t x, int32_t y, int32_t w,
                                    int32_t h, int32_t r, int32_t t,
                                    uint32_t color) {
    int32_t px = nsh_scale_coord(x), py = nsh_scale_coord(y);
    int32_t pw = nsh_scale_span(x, w), ph = nsh_scale_span(y, h);
    int32_t pr = nsh_scale_coord(r);
    int32_t pt = nsh_scale_coord(t);
    if (pt < 1) pt = 1;
    dui_draw_rrect_outline(&g_comp_gfx, px, py, pw, ph, pr, pt, color);
}

static void comp_draw_circle_fill(int32_t cx, int32_t cy, int32_t radius,
                                  uint32_t color) {
    int32_t pr = nsh_scale_coord(radius);
    if (pr < 1) pr = 1;
    dui_draw_circle_fill(&g_comp_gfx, nsh_scale_coord(cx),
                         nsh_scale_coord(cy), pr, color);
}

static bool pointer_in_rect(const nsh_rect_t *r) {
    if (!g_conn) return false;
    return g_conn->mouse_x >= r->x && g_conn->mouse_x < r->x + r->w &&
           g_conn->mouse_y >= r->y && g_conn->mouse_y < r->y + r->h;
}

static bool pointer_in_tl_group(const nsh_win_t *w) {
    if (!g_conn || g_conn->mouse_y < w->y - TITLE_H ||
        g_conn->mouse_y >= w->y)
        return false;
    int32_t cx0, cy0, cx1, cy1;
    /* filled by draw_traffic_lights helpers below */
    (void)cy0;
    (void)cy1;
    int32_t ox = w->x - WIN_BORDER;
    int32_t idx_max = 2;
    cx0 = ox + g_th.tl_pad;
    cx1 = ox + g_th.tl_pad + idx_max * g_th.tl_pitch;
    int32_t cy = w->y - TITLE_H + g_th.title_h / 2;
    (void)cy;
    return g_conn->mouse_x >= cx0 - g_th.tl_hit / 2 &&
           g_conn->mouse_x < cx1 + g_th.tl_hit / 2;
}

static uint32_t brighten(uint32_t c, int pct) {
    uint32_t r = (c >> 16) & 0xFFu, g = (c >> 8) & 0xFFu, b = c & 0xFFu;
    r = r + (255u - r) * (uint32_t)pct / 100u;
    g = g + (255u - g) * (uint32_t)pct / 100u;
    b = b + (255u - b) * (uint32_t)pct / 100u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

#define HIT_CONTENT 0
#define HIT_TITLE 1
#define HIT_CLOSE 2
#define HIT_MAXIMIZE 3
#define HIT_MINIMIZE 4
#define HIT_RESIZE 5

static const int k_tl_parts[3] = {HIT_CLOSE, HIT_MINIMIZE, HIT_MAXIMIZE};

static void button_center(const nsh_win_t *w, int part, int32_t *cx,
                          int32_t *cy) {
    int idx = 0;
    for (int i = 0; i < 3; i++)
        if (k_tl_parts[i] == part) idx = i;
    int32_t ox = w->x - WIN_BORDER;
    int32_t title_y = w->y - TITLE_H;
    *cx = ox + g_th.tl_pad + idx * g_th.tl_pitch;
    *cy = title_y + g_th.title_h / 2;
}

static void button_rect(const nsh_win_t *w, int part, nsh_rect_t *r) {
    int32_t cx, cy;
    button_center(w, part, &cx, &cy);
    r->x = cx - g_th.tl_hit / 2;
    r->y = cy - g_th.tl_hit / 2;
    r->w = g_th.tl_hit;
    r->h = g_th.tl_hit;
}

static bool button_enabled(const nsh_win_t *w, int part) {
    if (part == HIT_MAXIMIZE)
        return (w->flags & DESK_WIN_FLAG_MAXIMIZABLE) != 0;
    if (part == HIT_MINIMIZE)
        return (w->flags & DESK_WIN_FLAG_MINIMIZABLE) != 0;
    return true;
}

static void glyph_rect(int32_t x, int32_t y, int32_t w, int32_t h,
                       uint32_t color) {
    for (int32_t i = 0; i < w; i++) {
        blend_px(x + i, y, color, 256u);
        blend_px(x + i, y + h - 1, color, 256u);
    }
    for (int32_t j = 0; j < h; j++) {
        blend_px(x, y + j, color, 256u);
        blend_px(x + w - 1, y + j, color, 256u);
    }
}

static void draw_tl_glyph(int part, int32_t cx, int32_t cy, bool maximized,
                          uint32_t color) {
    if (part == HIT_CLOSE) {
        for (int i = -2; i <= 2; i++) {
            blend_px(cx + i, cy + i, color, 256u);
            blend_px(cx + i, cy - i, color, 256u);
        }
        blend_px(cx, cy, color, 256u);
    } else if (part == HIT_MINIMIZE) {
        for (int i = -3; i <= 3; i++) blend_px(cx + i, cy, color, 256u);
    } else if (!maximized) {
        glyph_rect(cx - 3, cy - 3, 7, 7, color);
    } else {
        glyph_rect(cx - 3, cy - 3, 5, 5, color);
        glyph_rect(cx - 1, cy - 1, 5, 5, color);
    }
}

typedef struct {
    uint32_t enabled_mask;
    uint32_t hover_mask;
    uint8_t focused;
    uint8_t group_hover;
    uint8_t maximized;
} nsh_tl_state_t;

static void nsh_tl_state(const nsh_win_t *w, nsh_tl_state_t *st) {
    memset(st, 0, sizeof(*st));
    if (!w) return;
    st->focused = w->focused ? 1 : 0;
    st->group_hover =
        (st->focused && pointer_in_tl_group(w)) ? 1 : 0;
    st->maximized = (w->state == DESK_WIN_STATE_MAXIMIZED) ? 1 : 0;
    for (int k = 0; k < 3; k++) {
        int part = k_tl_parts[k];
        if (button_enabled(w, part)) {
            st->enabled_mask |= 1u << k;
        }
        if (st->focused) {
            nsh_rect_t hit;
            button_rect(w, part, &hit);
            if (pointer_in_rect(&hit)) {
                st->hover_mask |= 1u << k;
            }
        }
    }
}

static uint32_t nsh_tl_fill_color(int part, bool hover) {
    uint32_t fill;
    if (part == HIT_CLOSE) {
        fill = g_th.tl_close;
    } else if (part == HIT_MINIMIZE) {
        fill = g_th.tl_min;
    } else {
        fill = g_th.tl_max;
    }
    if (hover) fill = brighten(fill, g_th.tl_hover_pct);
    return fill;
}

static void draw_traffic_lights_hover(const nsh_win_t *w,
                                      const nsh_tl_state_t *st) {
    if (!w || !st->focused) return;
    if (!st->group_hover && st->hover_mask == 0) return;
    for (int k = 0; k < 3; k++) {
        int part = k_tl_parts[k];
        bool hover = (st->hover_mask & (1u << k)) != 0;
        if (!st->group_hover && !hover) continue;
        bool enabled = (st->enabled_mask & (1u << k)) != 0;
        int32_t cx, cy;
        button_center(w, part, &cx, &cy);
        if (hover && enabled) {
            uint32_t fill = nsh_tl_fill_color(part, true);
            uint32_t ring = part == HIT_CLOSE ? g_th.tl_close_ring
                            : part == HIT_MINIMIZE ? g_th.tl_min_ring
                                                   : g_th.tl_max_ring;
            comp_draw_circle_fill(cx, cy, g_th.tl_d / 2,
                                  0xFF000000u | (ring & 0xFFFFFFu));
            comp_draw_circle_fill(cx, cy, g_th.tl_d / 2 - 1,
                                  0xFF000000u | (fill & 0xFFFFFFu));
            comp_draw_circle_fill(cx, cy - 2, 3, g_th.tl_highlight);
        }
        if (st->group_hover) {
            uint32_t glyph = enabled
                ? g_th.tl_glyph
                : ((g_th.tl_glyph & 0x00FFFFFFu) |
                   ((uint32_t)g_th.tl_glyph_alpha_disabled << 24));
            draw_tl_glyph(part, cx, cy, st->maximized != 0, glyph);
        }
    }
}

static void draw_traffic_lights(const nsh_win_t *w,
                                const nsh_tl_state_t *st) {
    bool focused = st->focused != 0;
    bool group_hover = st->group_hover != 0;
    for (int k = 0; k < 3; k++) {
        int part = k_tl_parts[k];
        int32_t cx, cy;
        button_center(w, part, &cx, &cy);
        bool hover = (st->hover_mask & (1u << k)) != 0;
        bool enabled = (st->enabled_mask & (1u << k)) != 0;

        uint32_t fill, ring;
        if (!enabled) {
            fill = g_th.tl_disabled_fill;
            ring = g_th.tl_disabled_ring;
        } else if (!focused) {
            fill = g_th.tl_inactive_fill;
            ring = g_th.tl_inactive_ring;
        } else {
            if (part == HIT_CLOSE) {
                fill = g_th.tl_close;
                ring = g_th.tl_close_ring;
            } else if (part == HIT_MINIMIZE) {
                fill = g_th.tl_min;
                ring = g_th.tl_min_ring;
            } else {
                fill = g_th.tl_max;
                ring = g_th.tl_max_ring;
            }
            if (hover) fill = brighten(fill, g_th.tl_hover_pct);
        }
        comp_draw_circle_fill(cx, cy, g_th.tl_d / 2,
                              0xFF000000u | (ring & 0xFFFFFFu));
        comp_draw_circle_fill(cx, cy, g_th.tl_d / 2 - 1,
                              0xFF000000u | (fill & 0xFFFFFFu));
        comp_draw_circle_fill(cx, cy - 2, 3, g_th.tl_highlight);
        if (group_hover) {
            uint32_t glyph = enabled
                ? g_th.tl_glyph
                : ((g_th.tl_glyph & 0x00FFFFFFu) |
                   ((uint32_t)g_th.tl_glyph_alpha_disabled << 24));
            draw_tl_glyph(part, cx, cy, st->maximized != 0, glyph);
        }
    }
}

static void title_text_box(dui_font_t *f, int32_t px, int32_t x0, int32_t oy,
                           int32_t avail, const char *text, bool focused) {
    int32_t cx0 = nsh_max(x0, g_clip_x0), cy0 = nsh_max(oy + 1, g_clip_y0);
    int32_t cx1 = nsh_min(x0 + avail, g_clip_x1),
            cy1 = nsh_min(oy + TITLE_H - 1, g_clip_y1);
    if (cx0 >= cx1 || cy0 >= cy1) return;
    if (px < DUI_FONT_MIN_PX) px = DUI_FONT_MIN_PX;
    int32_t spx = nsh_scale_coord(px);
    if (spx < DUI_FONT_MIN_PX) spx = DUI_FONT_MIN_PX;
    int32_t sx0 = nsh_scale_coord(x0), sy0 = nsh_scale_coord(oy + 1);
    int32_t sw = nsh_scale_span(x0, avail);
    int32_t sh = nsh_scale_span(oy + 1, TITLE_H - 2);
    int32_t scx0 = nsh_scale_coord(cx0), scy0 = nsh_scale_coord(cy0);
    int32_t scw = nsh_scale_span(cx0, cx1 - cx0);
    int32_t sch = nsh_scale_span(cy0, cy1 - cy0);
    dui_text_draw_box_clipped(&g_comp_gfx, f, spx, sx0, sy0, sw, sh, text,
                              0xFF000000u |
                                  (focused ? g_th.title_fg_active
                                           : g_th.title_fg_inactive),
                              DUI_ALIGN_CENTER, true, true, scx0, scy0, scw,
                              sch);
}

static void draw_title_text(const nsh_win_t *w, int32_t ox, int32_t oy,
                            int32_t ow) {
    int32_t cx_max, cy;
    button_center(w, HIT_MAXIMIZE, &cx_max, &cy);
    (void)cy;
    int32_t x0 = cx_max + g_th.tl_hit / 2 + 4;
    int32_t x1 = ox + ow - 8;
    int32_t avail = x1 - x0;
    if (avail <= 0) return;
    dui_font_t *f = dui_font_family(g_th.title_font);
    if (f == NULL) f = dui_font_role(DUI_FONT_ROLE_TITLE);
    int32_t px = g_th.title_font_px;
    char buf[DESK_MAX_TITLE + 8];
    const char *text = w->title;
    int32_t tw = dui_text_width(f, px, text);
    if (tw > avail) {
        int ell_w = dui_text_width(f, px, "\xE2\x80\xA6");
        int32_t budget = avail - ell_w;
        size_t n = 0;
        const char *t = text;
        while (*t != 0 && n + 4 < sizeof(buf)) {
            const char *next = t + 1;
            while ((*next & 0xC0) == 0x80) next++;
            size_t clen = (size_t)(next - t);
            if (n + clen >= sizeof(buf) - 1) break;
            memcpy(buf + n, t, clen);
            n += clen;
            buf[n] = 0;
            if (dui_text_width(f, px, buf) > budget) {
                n -= clen;
                buf[n] = 0;
                break;
            }
            t = next;
        }
        if (n == 0) {
            title_text_box(f, px, x0, oy, avail, "\xE2\x80\xA6", w->focused);
            return;
        }
        memcpy(buf + n, "\xE2\x80\xA6", 4);
        text = buf;
    } else {
        int32_t full_left = ox + (ow - tw) / 2;
        if (full_left >= x0 && full_left + tw <= x1) {
            title_text_box(f, px, ox, oy, ow, text, w->focused);
            return;
        }
    }
    title_text_box(f, px, x0, oy, avail, text, w->focused);
}

static void draw_window_frame_bg(const nsh_win_t *w) {
    if (!nsh_is_decorated(w)) return;
    int32_t ox = w->x - WIN_BORDER;
    int32_t oy = w->y - TITLE_H;
    int32_t ow = w->w + 2 * WIN_BORDER;
    int32_t oh = w->h + TITLE_H + WIN_BORDER;
    nsh_rect_t ext;
    nsh_win_extent(w, &ext);
    if (!clip_touches(ext.x, ext.y, ext.w, ext.h)) return;

    uint32_t sh_a =
        (uint32_t)(w->focused ? g_th.shadow_alpha_active
                              : g_th.shadow_alpha_inactive);
    sh_a = sh_a * 2u;
    if (sh_a > 96u) sh_a = 96u;
    int32_t r = WIN_RADIUS;
    unsigned long long _tsh = nsh_perf_ns();
    comp_draw_shadow_outer(
        ox, oy, ow, oh, r, g_th.shadow_blur, g_th.shadow_dy,
        ((sh_a & 0xFFu) << 24) | (g_th.shadow_color & 0xFFFFFFu), ox + r,
        oy + r, ow - 2 * r, oh - 2 * r);
    g_perf_shadow_ns += nsh_perf_ns() - _tsh;
    unsigned long long _tbd = nsh_perf_ns();
    nsh_surface_t *s = nsh_find_surface(w->surface_id);
    bool opaque_content = (s != NULL &&
                           (s->flags & DESK_SURFACE_FLAG_OPAQUE) != 0 &&
                           (int32_t)s->w >= w->w && (int32_t)s->h >= w->h);
    uint32_t body_col = g_th.title_active_bottom | 0xFF000000u;
    if (!opaque_content) {
        comp_draw_rrect_fill(ox, oy, ow, oh, WIN_RADIUS, body_col);
    } else {
        if (WIN_BORDER > 0) {
            int32_t side_h = w->h > r ? w->h - r : 0;
            if (side_h > 0) {
                fill_clipped(ox, w->y, WIN_BORDER, side_h, body_col);
                fill_clipped(w->x + w->w, w->y, WIN_BORDER, side_h, body_col);
            }
        }
        int32_t by0 = nsh_max(oy + oh - r - WIN_BORDER, g_clip_y0);
        int32_t by1 = nsh_min(oy + oh, g_clip_y1);
        int32_t bx0 = nsh_max(ox, g_clip_x0);
        int32_t bx1 = nsh_min(ox + ow, g_clip_x1);
        float bfx = (float)ox, bfy = (float)oy, bfw = (float)ow,
              bfh = (float)oh, bfr = (float)r;
        for (int32_t y = by0; y < by1; y++) {
            int32_t s0, s1;
            dui_rrect_inner_span(y, ox, oy, ow, oh, r, 1, &s0, &s1);
            for (int32_t x = bx0; x < bx1; x++) {
                if (x >= s0 && x < s1) {
                    comp_fill_cell(x, y, body_col);
                    continue;
                }
                float d = d_sdf((float)x + 0.5f, (float)y + 0.5f, bfx, bfy,
                                bfw, bfh, bfr);
                float cov = d_clamp(0.5f - d, 0.0f, 1.0f);
                if (cov > 0.0f)
                    blend_px(x, y, body_col,
                             (uint32_t)(cov * 256.0f + 0.5f));
            }
        }
    }

    g_perf_body_ns += nsh_perf_ns() - _tbd;
    unsigned long long _ttl = nsh_perf_ns();
    uint32_t ttop =
        (w->focused ? g_th.title_active_top : g_th.title_inactive_top) |
        0xFF000000u;
    uint32_t tbot =
        (w->focused ? g_th.title_active_bottom : g_th.title_inactive_bottom) |
        0xFF000000u;
    int32_t tr = (int32_t)((ttop >> 16) & 0xFFu),
            tg = (int32_t)((ttop >> 8) & 0xFFu),
            tb = (int32_t)(ttop & 0xFFu);
    int32_t br = (int32_t)((tbot >> 16) & 0xFFu),
            bg = (int32_t)((tbot >> 8) & 0xFFu),
            bb = (int32_t)(tbot & 0xFFu);
    float fx = (float)ox, fy = (float)oy, fw = (float)ow, fh = (float)oh,
          fr = (float)WIN_RADIUS;
    int32_t gy0 = nsh_max(oy, g_clip_y0),
            gy1 = nsh_min(oy + TITLE_H, g_clip_y1);
    int32_t gx0 = nsh_max(ox, g_clip_x0),
            gx1 = nsh_min(ox + ow, g_clip_x1);
    for (int32_t y = gy0; y < gy1; y++) {
        float t = (TITLE_H > 1) ? (float)(y - oy) / (float)(TITLE_H - 1)
                                : 0.0f;
        int32_t rr = tr + (int32_t)((float)(br - tr) * t);
        int32_t gg = tg + (int32_t)((float)(bg - tg) * t);
        int32_t bl = tb + (int32_t)((float)(bb - tb) * t);
        uint32_t col = 0xFF000000u | ((uint32_t)rr << 16) |
                       ((uint32_t)gg << 8) | (uint32_t)bl;
        int32_t s0, s1;
        dui_rrect_inner_span(y, ox, oy, ow, oh, WIN_RADIUS, 1, &s0, &s1);
        for (int32_t x = gx0; x < gx1; x++) {
            if (x >= s0 && x < s1) {
                comp_fill_cell(x, y, col);
                continue;
            }
            float d = d_sdf((float)x + 0.5f, (float)y + 0.5f, fx, fy, fw, fh,
                            fr);
            float cov = d_clamp(0.5f - d, 0.0f, 1.0f);
            if (cov > 0.0f)
                blend_px(x, y, col, (uint32_t)(cov * 256.0f + 0.5f));
        }
    }

    int32_t line_l = ox + WIN_BORDER;
    int32_t line_r = ox + ow - WIN_BORDER - 1;
    if (line_l <= line_r)
        blend_hline(line_l, line_r, oy + TITLE_H - 1, g_th.title_hairline);
    g_perf_title_ns += nsh_perf_ns() - _ttl;
}

static void draw_window_frame_fg(const nsh_win_t *w,
                                 const nsh_tl_state_t *tl) {
    if (!nsh_is_decorated(w)) return;
    int32_t ox = w->x - WIN_BORDER;
    int32_t oy = w->y - TITLE_H;
    int32_t ow = w->w + 2 * WIN_BORDER;
    unsigned long long _ttlf = nsh_perf_ns();
    draw_traffic_lights(w, tl);
    g_perf_tl_ns += nsh_perf_ns() - _ttlf;
    unsigned long long _ttx = nsh_perf_ns();
    draw_title_text(w, ox, oy, ow);
    g_perf_text_ns += nsh_perf_ns() - _ttx;
}

typedef struct {
    bool used;
    uint32_t last_use;
    int32_t tw, th;
    uint32_t stride;
    uint64_t phys;
    long shm_id;
    unsigned long va;
    int32_t kw, kh, kpr, kblur, kdy;
    uint32_t kcolor;
    uint32_t ktheme;
    uint32_t kflags;
    uint32_t kstate;
    uint32_t ktitle;
    uint8_t kfocused, kopaque;
} nsh_frame_cache_t;

static nsh_frame_cache_t g_frame_cache[NSH_FRAME_CACHE_SLOTS];
static uint32_t g_frame_use_seq;

static void nsh_frame_cache_release(nsh_frame_cache_t *e) {
    if (!e || !e->used) return;
    if (e->shm_id > 0) {
        (void)mk_shm_unmap(e->shm_id, e->va);
        (void)mk_shm_destroy(e->shm_id);
    }
    memset(e, 0, sizeof(*e));
}

static void nsh_frame_cache_release_all(void) {
    for (int i = 0; i < NSH_FRAME_CACHE_SLOTS; i++) {
        nsh_frame_cache_release(&g_frame_cache[i]);
    }
}

static nsh_frame_cache_t *nsh_frame_cache_get(
    nsh_conn_t *c, const nsh_win_t *w, int32_t pw, int32_t ph, int32_t pr,
    int32_t pblur, int32_t pdy, uint32_t color, bool opaque_content) {
    nsh_tl_state_t tl;
    nsh_tl_state(w, &tl);
    /* Hover feedback is drawn as a small overlay after the cached frame so
     * pointer movement over the titlebar never thrashes the frame texture. */
    tl.hover_mask = 0;
    tl.group_hover = 0;
    uint32_t title_hash =
        nsh_hash_bytes(w->title, (unsigned long)strlen(w->title));
    for (int i = 0; i < NSH_FRAME_CACHE_SLOTS; i++) {
        nsh_frame_cache_t *e = &g_frame_cache[i];
        if (e->used && e->kw == w->w && e->kh == w->h && e->kpr == pr &&
            e->kblur == pblur && e->kdy == pdy && e->kcolor == color &&
            e->ktheme == g_theme_hash && e->kfocused == (w->focused ? 1 : 0) &&
            e->kopaque == (opaque_content ? 1 : 0) &&
            e->kflags == w->flags && e->kstate == w->state &&
            e->ktitle == title_hash) {
            e->last_use = ++g_frame_use_seq;
            return e;
        }
    }
    int slot = -1;
    uint32_t oldest = 0xffffffffu;
    for (int i = 0; i < NSH_FRAME_CACHE_SLOTS; i++) {
        if (!g_frame_cache[i].used) {
            slot = i;
            break;
        }
        if (g_frame_cache[i].last_use < oldest) {
            oldest = g_frame_cache[i].last_use;
            slot = i;
        }
    }
    if (slot < 0) return NULL;
    int32_t tw = pw + 2 * pblur;
    int32_t th = ph + 2 * pblur;
    if (tw <= 0 || th <= 0 || tw > GPU_COMP_MAX_DIM || th > GPU_COMP_MAX_DIM) {
        return NULL;
    }
    uint32_t stride = ((uint32_t)tw * 4u + 63u) & ~63u;
    unsigned long bytes =
        (((unsigned long)stride * (unsigned long)th) + 4095UL) & ~4095UL;
    if (bytes == 0 || bytes > NSH_SHADOW_MAX_BYTES) return NULL;
    nsh_frame_cache_t *e = &g_frame_cache[slot];
    nsh_frame_cache_release(e);
    long id = mk_shm_create_flags(bytes, MK_SHM_READ | MK_SHM_WRITE,
                                  MK_SHM_CREATE_CONTIG);
    if (id <= 0) return NULL;
    unsigned long va =
        NSH_FRAME_VA_BASE + (unsigned long)slot * NSH_FRAME_VA_STRIDE;
    if (mk_shm_map(id, va, MK_SHM_READ | MK_SHM_WRITE) != 0) {
        (void)mk_shm_destroy(id);
        return NULL;
    }
    long pa = mk_shm_phys(id);
    if (pa <= 0 || ((uint64_t)(unsigned long)pa & 63ULL) != 0) {
        (void)mk_shm_unmap(id, va);
        (void)mk_shm_destroy(id);
        return NULL;
    }
    uint32_t *pixels = (uint32_t *)va;
    memset(pixels, 0, bytes);

    gfx_t saved_gfx = g_comp_gfx;
    int32_t saved_cx0 = g_clip_x0, saved_cy0 = g_clip_y0;
    int32_t saved_cx1 = g_clip_x1, saved_cy1 = g_clip_y1;
    int saved_inc = g_in_chrome_render;
    gfx_t sg;
    gfx_init(&sg, pixels, (uint32_t)tw, (uint32_t)th, stride);
    g_comp_gfx = sg;
    g_clip_x0 = 0;
    g_clip_y0 = 0;
    g_clip_x1 = tw;
    g_clip_y1 = th;
    g_in_chrome_render = 1;
    dui_draw_set_clip(0, 0, tw, th);
    nsh_win_t lw = *w;
    lw.x = pblur + WIN_BORDER;
    lw.y = (pblur - pdy) + TITLE_H + WIN_BORDER;
    draw_window_frame_bg(&lw);
    draw_window_frame_fg(&lw, &tl);
    g_in_chrome_render = saved_inc;
    g_comp_gfx = saved_gfx;
    g_clip_x0 = saved_cx0;
    g_clip_y0 = saved_cy0;
    g_clip_x1 = saved_cx1;
    g_clip_y1 = saved_cy1;
    nsh_dui_clip_restore();
    (void)mk_cache_flush(va, bytes);

    memset(e, 0, sizeof(*e));
    e->used = true;
    e->last_use = ++g_frame_use_seq;
    e->tw = tw;
    e->th = th;
    e->stride = stride;
    e->phys = (uint64_t)(unsigned long)pa;
    e->shm_id = id;
    e->va = va;
    e->kw = w->w;
    e->kh = w->h;
    e->kpr = pr;
    e->kblur = pblur;
    e->kdy = pdy;
    e->kcolor = color;
    e->ktheme = g_theme_hash;
    e->kflags = w->flags;
    e->kstate = w->state;
    e->ktitle = title_hash;
    e->kfocused = w->focused ? 1 : 0;
    e->kopaque = opaque_content ? 1 : 0;
    (void)c;
    return e;
}

static int nsh_frame_cache_apply(nsh_conn_t *c, const nsh_win_t *w) {
    if (!c || !w || !c->gpu_comp || !c->fb || !nsh_is_decorated(w)) return 0;
    if (c->scale_x1000 != 1000u) return 0;
    if ((c->gpu_flags & (GPU_COMP_COPY | GPU_COMP_BLEND)) !=
        (GPU_COMP_COPY | GPU_COMP_BLEND)) {
        return 0;
    }
    int32_t ox = w->x - WIN_BORDER;
    int32_t oy = w->y - TITLE_H;
    int32_t ow = w->w + 2 * WIN_BORDER;
    int32_t oh = w->h + TITLE_H + WIN_BORDER;
    int32_t px = nsh_scale_coord(ox), py = nsh_scale_coord(oy);
    int32_t pw = nsh_scale_span(ox, ow), ph = nsh_scale_span(oy, oh);
    int32_t pr = nsh_scale_coord(WIN_RADIUS);
    int32_t pblur = nsh_scale_coord(g_th.shadow_blur);
    int32_t pdy = nsh_scale_coord(oy + g_th.shadow_dy) - py;
    if (pblur <= 0 || pw <= 0 || ph <= 0) return 0;
    uint32_t sh_a =
        (uint32_t)(w->focused ? g_th.shadow_alpha_active
                              : g_th.shadow_alpha_inactive);
    sh_a = sh_a * 2u;
    if (sh_a > 96u) sh_a = 96u;
    uint32_t color =
        ((sh_a & 0xFFu) << 24) | (g_th.shadow_color & 0xFFFFFFu);
    nsh_surface_t *s = nsh_find_surface(w->surface_id);
    bool opaque_content = (s != NULL &&
                           (s->flags & DESK_SURFACE_FLAG_OPAQUE) != 0 &&
                           (int32_t)s->w >= w->w && (int32_t)s->h >= w->h);
    nsh_frame_cache_t *e =
        nsh_frame_cache_get(c, w, pw, ph, pr, pblur, pdy, color, opaque_content);
    if (!e) return 0;
    int32_t dx0 = px - pblur;
    int32_t dy0 = py - pblur + pdy;
    int32_t cx0 = nsh_scale_coord(g_clip_x0);
    int32_t cy0 = nsh_scale_coord(g_clip_y0);
    int32_t cx1 = nsh_scale_coord(g_clip_x1);
    int32_t cy1 = nsh_scale_coord(g_clip_y1);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > (int32_t)c->buf_w) cx1 = (int32_t)c->buf_w;
    if (cy1 > (int32_t)c->buf_h) cy1 = (int32_t)c->buf_h;
    int32_t x0 = dx0 > cx0 ? dx0 : cx0;
    int32_t y0 = dy0 > cy0 ? dy0 : cy0;
    int32_t x1 = dx0 + e->tw < cx1 ? dx0 + e->tw : cx1;
    int32_t y1 = dy0 + e->th < cy1 ? dy0 + e->th : cy1;
    if (x0 >= x1 || y0 >= y1) return 1;
    nsh_surface_t view;
    memset(&view, 0, sizeof(view));
    view.used = true;
    view.pixels = (uint32_t *)e->va;
    view.phys = e->phys;
    view.w = (uint32_t)e->tw;
    view.h = (uint32_t)e->th;
    view.buf_w = (uint32_t)e->tw;
    view.buf_h = (uint32_t)e->th;
    view.stride = e->stride;
    if (!nsh_gpu_blit_rect(&view, x0 - dx0, y0 - dy0, x1 - x0, y1 - y0, x0,
                           y0, x1 - x0, y1 - y0, true)) {
        return 0;
    }
    nsh_tl_state_t tl;
    nsh_tl_state(w, &tl);
    if (tl.group_hover || tl.hover_mask) {
        nsh_gpu_sync(c);
        unsigned long long _th = nsh_perf_ns();
        draw_traffic_lights_hover(w, &tl);
        g_perf_tl_ns += nsh_perf_ns() - _th;
    }
    return 1;
}

static void draw_window_border(const nsh_win_t *w) {
    if (!nsh_is_decorated(w)) return;
    int32_t ox = w->x - WIN_BORDER;
    int32_t oy = w->y - TITLE_H;
    int32_t ow = w->w + 2 * WIN_BORDER;
    int32_t oh = w->h + TITLE_H + WIN_BORDER;
    if (!clip_touches(ox, oy, ow, oh)) return;
    comp_draw_rrect_outline(ox, oy, ow, oh, WIN_RADIUS, 1,
                            g_th.win_border_outer);
    if (ow > 2 && oh > 2 && WIN_RADIUS > 1)
        comp_draw_rrect_outline(ox + 1, oy + 1, ow - 2, oh - 2,
                                WIN_RADIUS - 1, 1, g_th.win_border_inner);
}

/* ---- blitting and compositor --------------------------------------------- */

#define NSH_RR_CPU_MAX 64

/* Repaint one rounded-rectangle corner pixel box with exact SDF coverage. */
static void nsh_cpu_blit_rr_box(const nsh_surface_t *s, int32_t pdx,
                                int32_t pdy, int32_t spx, bool alpha,
                                int32_t prx, int32_t pry, int32_t prw,
                                int32_t prh, int32_t prr, int32_t bx0,
                                int32_t by0, int32_t bx1, int32_t by1) {
    if (!s || !s->pixels || !g_comp_gfx.px) return;
    int32_t sbw = s->buf_w ? (int32_t)s->buf_w : (int32_t)s->w;
    int32_t sbh = s->buf_h ? (int32_t)s->buf_h : (int32_t)s->h;
    for (int32_t py = by0; py < by1; py++) {
        int32_t sy = py - pdy;
        if (sy < 0 || sy >= sbh) continue;
        uint32_t *dst_row =
            g_comp_gfx.px + (uint32_t)py * g_comp_gfx.stride_px;
        const uint32_t *src_row = s->pixels + (uint32_t)sy * (uint32_t)spx;
        for (int32_t px = bx0; px < bx1; px++) {
            int32_t sx = px - pdx;
            if (sx < 0 || sx >= sbw) continue;
            uint32_t sp = src_row[sx];
            float d = d_sdf((float)px + 0.5f, (float)py + 0.5f,
                            (float)prx, (float)pry, (float)prw,
                            (float)prh, (float)prr);
            uint32_t cov =
                (uint32_t)(d_clamp(0.5f - d, 0.0f, 1.0f) * 256.0f + 0.5f);
            if (cov == 0u) continue;
            if (cov != 256u) {
                uint32_t sa = sp >> 24;
                if (sa == 0u) continue;
                sa = (sa * cov) >> 8;
                if (sa == 255u) {
                    dst_row[px] = sp | 0xFF000000u;
                } else {
                    dst_row[px] =
                        d_blend(dst_row[px],
                                (sp & 0x00FFFFFFu) | (sa << 24));
                }
                continue;
            }
            if (!alpha) {
                dst_row[px] = sp | 0xFF000000u;
                continue;
            }
            uint32_t sa = sp >> 24;
            if (sa == 0u) continue;
            if (sa == 255u) {
                dst_row[px] = sp | 0xFF000000u;
                continue;
            }
            dst_row[px] =
                d_blend(dst_row[px], (sp & 0x00FFFFFFu) | (sa << 24));
        }
    }
}

/* GPU-composite the interior of a same-scale rounded window and let the CPU
 * handle only the four small corner boxes. */
static int nsh_gpu_blit_rr_fast(const nsh_surface_t *s, int32_t pdx,
                                int32_t pdy, int32_t spx, bool alpha,
                                int32_t prx, int32_t pry, int32_t prw,
                                int32_t prh, int32_t prr, int32_t px0,
                                int32_t py0, int32_t px1, int32_t py1) {
    int32_t eff = prr;
    if (eff < 0) eff = 0;
    int32_t maxr = nsh_min(prw, prh) / 2;
    if (eff > maxr) eff = maxr;
    if (eff == 0) {
        return nsh_gpu_blit_rect(s, px0 - pdx, py0 - pdy, px1 - px0,
                                 py1 - py0, px0, py0, px1 - px0,
                                 py1 - py0, alpha);
    }
    if (eff > NSH_RR_CPU_MAX || prw <= 2 * eff || prh <= 2 * eff) {
        return 0;
    }
    int32_t ix0 = prx + eff;
    int32_t ix1 = prx + prw - eff;
    int32_t iy0 = pry + eff;
    int32_t iy1 = pry + prh - eff;
    if (ix0 >= ix1 || iy0 >= iy1) {
        return 0;
    }
    bool hits_corners = (px0 < ix0 || px1 > ix1) &&
                        (py0 < iy0 || py1 > iy1);
    if (!hits_corners) {
        return nsh_gpu_blit_rect(s, px0 - pdx, py0 - pdy, px1 - px0,
                                 py1 - py0, px0, py0, px1 - px0,
                                 py1 - py0, alpha);
    }
    const int32_t rx[3] = {ix0, prx, ix1};
    const int32_t ry[3] = {pry, iy0, iy0};
    const int32_t rw[3] = {ix1 - ix0, eff, eff};
    const int32_t rh[3] = {prh, iy1 - iy0, iy1 - iy0};
    for (int i = 0; i < 3; i++) {
        int32_t bx0 = nsh_max(rx[i], px0);
        int32_t by0 = nsh_max(ry[i], py0);
        int32_t bx1 = nsh_min(rx[i] + rw[i], px1);
        int32_t by1 = nsh_min(ry[i] + rh[i], py1);
        if (bx0 >= bx1 || by0 >= by1) continue;
        if (!nsh_gpu_blit_rect(s, bx0 - pdx, by0 - pdy, bx1 - bx0,
                               by1 - by0, bx0, by0, bx1 - bx0,
                               by1 - by0, alpha)) {
            return 0;
        }
    }
    /* CPU corner blending reads/writes the destination framebuffer, so the
     * queued GPU interior blits must complete first. */
    nsh_gpu_sync(g_conn);
    const int32_t cx[4] = {prx, ix1, prx, ix1};
    const int32_t cy[4] = {pry, pry, iy1, iy1};
    for (int i = 0; i < 4; i++) {
        int32_t bx0 = nsh_max(cx[i], px0);
        int32_t by0 = nsh_max(cy[i], py0);
        int32_t bx1 = nsh_min(cx[i] + eff, px1);
        int32_t by1 = nsh_min(cy[i] + eff, py1);
        if (bx0 >= bx1 || by0 >= by1) continue;
        nsh_cpu_blit_rr_box(s, pdx, pdy, spx, alpha, prx, pry, prw, prh,
                            eff, bx0, by0, bx1, by1);
    }
    return 1;
}

static void nsh_blit_surface(const nsh_surface_t *s, int32_t dx, int32_t dy,
                             bool alpha, const nsh_rect_t *clip_rr,
                             int32_t rr_radius) {
    if (!s || !s->pixels || s->w == 0 || s->h == 0) return;
    int32_t x0 = nsh_max(dx, g_clip_x0);
    int32_t y0 = nsh_max(dy, g_clip_y0);
    int32_t x1 = nsh_min(dx + (int32_t)s->w, g_clip_x1);
    int32_t y1 = nsh_min(dy + (int32_t)s->h, g_clip_y1);
    if (clip_rr) {
        x0 = nsh_max(x0, clip_rr->x);
        y0 = nsh_max(y0, clip_rr->y);
        x1 = nsh_min(x1, clip_rr->x + clip_rr->w);
        y1 = nsh_min(y1, clip_rr->y + clip_rr->h);
    }
    if (x0 >= x1 || y0 >= y1) return;

    int32_t pdx = nsh_scale_coord(dx);
    int32_t pdy = nsh_scale_coord(dy);
    int32_t pdw = nsh_scale_span(dx, (int32_t)s->w);
    int32_t pdh = nsh_scale_span(dy, (int32_t)s->h);
    if (pdw <= 0 || pdh <= 0) return;
    int32_t px0 = nsh_scale_coord(x0), px1 = nsh_scale_coord(x1);
    int32_t py0 = nsh_scale_coord(y0), py1 = nsh_scale_coord(y1);
    if (px0 < pdx) px0 = pdx;
    if (py0 < pdy) py0 = pdy;
    if (px1 > pdx + pdw) px1 = pdx + pdw;
    if (py1 > pdy + pdh) py1 = pdy + pdh;
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (int32_t)g_comp_gfx.w) px1 = (int32_t)g_comp_gfx.w;
    if (py1 > (int32_t)g_comp_gfx.h) py1 = (int32_t)g_comp_gfx.h;
    if (px0 >= px1 || py0 >= py1) return;

    int32_t spx = (int32_t)(s->stride / 4u);
    int32_t sbw = s->buf_w ? (int32_t)s->buf_w : (int32_t)s->w;
    int32_t sbh = s->buf_h ? (int32_t)s->buf_h : (int32_t)s->h;
    if (spx <= 0 || sbw <= 0 || sbh <= 0) return;

    bool use_rr = clip_rr != NULL;
    int32_t prx = 0, pry = 0, prw = 0, prh = 0, prr = 0;
    if (use_rr) {
        prx = nsh_scale_coord(clip_rr->x);
        pry = nsh_scale_coord(clip_rr->y);
        prw = nsh_scale_span(clip_rr->x, clip_rr->w);
        prh = nsh_scale_span(clip_rr->y, clip_rr->h);
        prr = nsh_scale_coord(rr_radius);
    }
    if (g_conn && g_conn->gpu_comp && s->phys &&
        (g_conn->gpu_flags & GPU_COMP_COPY) != 0) {
        if (use_rr) {
            if (sbw == pdw && sbh == pdh &&
                nsh_gpu_blit_rr_fast(s, pdx, pdy, spx, alpha, prx, pry, prw,
                                     prh, prr, px0, py0, px1, py1)) {
                return;
            }
        } else if (sbw == pdw && sbh == pdh) {
            int32_t sw = px1 - px0;
            int32_t sh = py1 - py0;
            if (nsh_gpu_blit_rect(s, px0 - pdx, py0 - pdy, sw, sh, px0,
                                  py0, sw, sh, alpha)) {
                return;
            }
        } else if (px0 == pdx && py0 == pdy && px1 == pdx + pdw &&
                   py1 == pdy + pdh) {
            if (nsh_gpu_blit_rect(s, 0, 0, sbw, sbh, pdx, pdy, pdw, pdh,
                                  alpha)) {
                return;
            }
        }
    }

    /* CPU fallback writes the destination directly; flush queued GPU ops
     * first so the software pixels are not overwritten later. */
    if (!g_in_chrome_render) {
        nsh_gpu_sync(g_conn);
    }
    /* Fast path: same physical scale (e.g. NSH inner surfaces into the HiDPI
     * root buffer) and no rounded-corner clipping. */
    if (!use_rr && sbw == pdw && sbh == pdh) {
        if (!alpha) {
            for (int32_t py = py0; py < py1; py++) {
                const uint32_t *src = s->pixels + (uint32_t)(py - pdy) * spx +
                                      (uint32_t)(px0 - pdx);
                uint32_t *dst = g_comp_gfx.px +
                                (uint32_t)py * g_comp_gfx.stride_px + px0;
                for (int32_t i = 0; i < px1 - px0; i++)
                    dst[i] = src[i] | 0xFF000000u;
            }
        } else {
            for (int32_t py = py0; py < py1; py++) {
                const uint32_t *src = s->pixels + (uint32_t)(py - pdy) * spx +
                                      (uint32_t)(px0 - pdx);
                uint32_t *dst = g_comp_gfx.px +
                                (uint32_t)py * g_comp_gfx.stride_px;
                for (int32_t px = px0; px < px1; px++) {
                    uint32_t sp = src[px - px0];
                    uint32_t sa = sp >> 24;
                    if (sa == 0u) continue;
                    if (sa == 255u) {
                        dst[px] = sp | 0xFF000000u;
                        continue;
                    }
                    dst[px] =
                        d_blend(dst[px], (sp & 0x00FFFFFFu) | (sa << 24));
                }
            }
        }
        return;
    }

    for (int32_t py = py0; py < py1; py++) {
        int32_t sy = (int32_t)(((long long)(py - pdy) * sbh) / pdh);
        if (sy < 0) sy = 0;
        if (sy >= sbh) sy = sbh - 1;
        const uint32_t *src_row = s->pixels + (uint32_t)sy * (uint32_t)spx;
        uint32_t *dst = g_comp_gfx.px +
                        (uint32_t)py * g_comp_gfx.stride_px;
        long long num = (long long)(px0 - pdx) * sbw;
        int32_t sx = (int32_t)(num / pdw);
        long long acc = num % pdw;
        int32_t s0 = 0, s1 = 0;
        if (use_rr) {
            dui_rrect_inner_span(py, prx, pry, prw, prh, prr, 1, &s0, &s1);
        }
        for (int32_t px = px0; px < px1; px++) {
            if (sx < 0) sx = 0;
            if (sx >= sbw) sx = sbw - 1;
            uint32_t sp = src_row[sx];
            if (use_rr && (px < s0 || px >= s1)) {
                float d = d_sdf((float)px + 0.5f, (float)py + 0.5f,
                                (float)prx, (float)pry, (float)prw,
                                (float)prh, (float)prr);
                uint32_t cov =
                    (uint32_t)(d_clamp(0.5f - d, 0.0f, 1.0f) * 256.0f + 0.5f);
                if (cov == 0u) goto next_px;
                if (cov != 256u) {
                    uint32_t sa = sp >> 24;
                    if (sa == 0u) goto next_px;
                    sa = (sa * cov) >> 8;
                    if (sa == 255u) {
                        dst[px] = sp | 0xFF000000u;
                        goto next_px;
                    }
                    dst[px] = d_blend(dst[px],
                                      (sp & 0x00FFFFFFu) | (sa << 24));
                    goto next_px;
                }
            }
            if (!alpha) {
                dst[px] = sp | 0xFF000000u;
                goto next_px;
            }
            uint32_t sa = sp >> 24;
            if (sa == 0u) goto next_px;
            if (sa == 255u) {
                dst[px] = sp | 0xFF000000u;
                goto next_px;
            }
            dst[px] = d_blend(dst[px], (sp & 0x00FFFFFFu) | (sa << 24));
        next_px:
            acc += sbw;
            while (acc >= pdw) {
                acc -= pdw;
                sx++;
            }
        }
    }
}

static void nsh_compose_region(nsh_conn_t *c, int32_t x0, int32_t y0,
                               int32_t x1, int32_t y1) {
    if (!c || !c->fb || c->width == 0 || c->height == 0) return;
    x0 = nsh_clamp(x0, 0, (int32_t)c->width);
    y0 = nsh_clamp(y0, 0, (int32_t)c->height);
    x1 = nsh_clamp(x1, 0, (int32_t)c->width);
    y1 = nsh_clamp(y1, 0, (int32_t)c->height);
    if (x0 >= x1 || y0 >= y1) return;

    gfx_init(&g_comp_gfx, c->fb, c->buf_w, c->buf_h, c->stride);
    set_clip(x0, y0, x1, y1);
    fill_clipped(x0, y0, x1 - x0, y1 - y0, 0xFF12151A);

    nsh_win_t *order[NSH_MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *w = &c->wins[i];
        if (!w->used || !w->mapped) continue;
        if (!nsh_find_surface(w->surface_id)) continue;
        nsh_rect_t ext;
        nsh_win_extent(w, &ext);
        if (!clip_touches(ext.x, ext.y, ext.w, ext.h)) continue;
        order[n++] = w;
    }
    for (int i = 1; i < n; i++) {
        nsh_win_t *key = order[i];
        uint32_t kl = nsh_win_layer(key);
        int j = i - 1;
        while (j >= 0) {
            uint32_t jl = nsh_win_layer(order[j]);
            if (jl < kl || (jl == kl && order[j]->z <= key->z)) break;
            order[j + 1] = order[j];
            j--;
        }
        order[j + 1] = key;
    }

    for (int i = 0; i < n; i++) {
        nsh_win_t *w = order[i];
        nsh_surface_t *s = nsh_find_surface(w->surface_id);
        if (!s) continue;
        bool decorated = nsh_is_decorated(w);
        unsigned long long _tf = nsh_perf_ns();
        if (decorated) {
            if (!nsh_frame_cache_apply(c, w)) {
                draw_window_frame_bg(w);
                nsh_tl_state_t tl;
                nsh_tl_state(w, &tl);
                draw_window_frame_fg(w, &tl);
            }
        }
        g_perf_chrome_ns += nsh_perf_ns() - _tf;
        if (w->w > (int32_t)s->w || w->h > (int32_t)s->h)
            fill_clipped(w->x, w->y, w->w, w->h, 0xFF10141Cu);
        bool alpha = (s->flags & DESK_SURFACE_FLAG_OPAQUE) == 0;
        unsigned long long _tb = nsh_perf_ns();
        if (decorated) {
            nsh_rect_t outer;
            nsh_win_outer_rect(w, &outer);
            nsh_blit_surface(s, w->x, w->y, alpha, &outer, WIN_RADIUS);
            /* Border is drawn by the CPU over the GPU-composited content. */
            nsh_gpu_sync(c);
            draw_window_border(w);
        } else {
            nsh_blit_surface(s, w->x, w->y, alpha, NULL, 0);
        }
        g_perf_blit_ns += nsh_perf_ns() - _tb;
    }
    dui_draw_clear_clip();
}

static void nsh_poll_xclient(nsh_conn_t *c);

static void nsh_emit_frame_done(nsh_conn_t *c) {
    for (int i = 0; i < NSH_MAX_SURFACES; i++) {
        nsh_surface_t *s = &c->surfaces[i];
        if (!s->used || !s->pending_frame) continue;
        nsh_win_t *w = nsh_find_win(s->bound_win_id);
        if (w) {
            nsh_desk_event_t ev;
            memset(&ev, 0, sizeof(ev));
            ev.kind = DESK_EVT_FRAME_DONE;
            ev.win_id = w->id;
            ev.u0 = s->pending_frame_id;
            long ms = oa_clock_ms();
            ev.u1 = (uint32_t)(ms > 0 ? ms * 1000 : 0);
            nsh_push_event(c, &ev);
        }
        s->pending_frame = false;
    }
}

static int nsh_present_damage(nsh_conn_t *c, const nsh_rect_t *rects, int n,
                              unsigned long long sum_area, int32_t bx0,
                              int32_t by0, int32_t bx1, int32_t by1) {
    if (!c->xwin_ready || n <= 0) return 0;
    int64_t bw = (int64_t)bx1 - bx0;
    int64_t bh = (int64_t)by1 - by0;
    if (bw <= 0 || bh <= 0) return 0;
    unsigned long long box_area =
        (unsigned long long)bw * (unsigned long long)bh;
    /* If the damage rects are far apart, presenting each rect avoids
     * copying/scanning the mostly-unchanged bounding box between them. */
    int split = n > 1 && n <= 8 && sum_area > 0 &&
                box_area > sum_area * 2ULL;
    if (!split) {
        if (bx0 <= 0 && by0 <= 0 && bx1 >= (int32_t)c->width &&
            by1 >= (int32_t)c->height) {
            return xclient_window_present(c->xwin) == 0;
        }
        return xclient_window_present_rect(c->xwin, bx0, by0, (uint32_t)bw,
                                           (uint32_t)bh) == 0;
    }
    int counted = 0;
    for (int i = 0; i < n; i++) {
        if (rects[i].w <= 0 || rects[i].h <= 0) continue;
        unsigned int flags =
            counted ? XCLIENT_PRESENT_FLAG_NO_FPS : 0U;
        if (xclient_window_present_rect_flags(
                c->xwin, rects[i].x, rects[i].y, (uint32_t)rects[i].w,
                (uint32_t)rects[i].h, flags) != 0) {
            return 0;
        }
        counted = 1;
    }
    return 1;
}

static void nsh_screenshot_poll_request(nsh_conn_t *c, long now) {
    if (!c || !c->used || now < 0) return;
    if (c->last_screenshot_req_ms != 0 &&
        (uint64_t)now - c->last_screenshot_req_ms < 500u) {
        return;
    }
    c->last_screenshot_req_ms =
        (uint64_t)now != 0 ? (uint64_t)now : 1u;
    oa_stat_t st;
    if (oa_stat("/fat/.screenshot", &st) == 0) {
        (void)oa_unlink("/fat/.screenshot");
        c->screenshot_pending = true;
    }
}

static void nsh_pump(nsh_conn_t *c) {
    if (!c || !c->used) return;
    nsh_screenshot_poll_request(c, oa_clock_ms());
    unsigned long long _tp0 = nsh_perf_ns();
    nsh_poll_xclient(c);
    (void)nsh_gpu_try_recover(c);
    unsigned long long _tpoll = nsh_perf_ns();
    int have_damage = c->ndamage > 0 && c->fb;
    long frame_start_ms = oa_clock_ms();
    unsigned long frame_interval =
        (c->buttons || c->drag_win_id || c->resize_win_id)
            ? NSH_DRAG_FRAME_MS : NSH_FRAME_MS;
    int frame_deferred = 0;
    if (have_damage && c->next_frame_ms > 0 && frame_start_ms >= 0 &&
        frame_start_ms < c->next_frame_ms) {
        /* Pace compositor/present at a fixed cadence and always render the
         * latest accumulated damage/window state, rather than starting a
         * fresh present for every input event. */
        frame_deferred = 1;
    }
    if (have_damage && !frame_deferred) {
        nsh_rect_t rects[NSH_MAX_DAMAGE];
        int n = c->ndamage;
        if (n > NSH_MAX_DAMAGE) n = NSH_MAX_DAMAGE;
        int32_t bx0 = c->damage[0].x;
        int32_t by0 = c->damage[0].y;
        int32_t bx1 = bx0 + c->damage[0].w;
        int32_t by1 = by0 + c->damage[0].h;
        unsigned long long sum_area = 0;
        for (int i = 0; i < n; i++) {
            rects[i] = c->damage[i];
            int32_t x1 = rects[i].x + rects[i].w;
            int32_t y1 = rects[i].y + rects[i].h;
            if (rects[i].x < bx0) bx0 = rects[i].x;
            if (rects[i].y < by0) by0 = rects[i].y;
            if (x1 > bx1) bx1 = x1;
            if (y1 > by1) by1 = y1;
            if (rects[i].w > 0 && rects[i].h > 0) {
                sum_area += (unsigned long long)rects[i].w *
                            (unsigned long long)rects[i].h;
            }
        }
        c->ndamage = 0;
        c->gpu_dirty = 0;
        for (int i = 0; i < n; i++) {
            nsh_rect_t *r = &rects[i];
            nsh_compose_region(c, r->x, r->y, r->x + r->w, r->y + r->h);
        }
        unsigned long long _tcomp = nsh_perf_ns();
        nsh_gpu_sync(c);
        unsigned long long _tsync = nsh_perf_ns();
        int presented = nsh_present_damage(c, rects, n, sum_area, bx0, by0,
                                           bx1, by1);
        if (presented) {
            nsh_fps_note_present(c, oa_clock_ms());
        }
        unsigned long long _tpres = nsh_perf_ns();
        g_perf_poll_ns += _tpoll - _tp0;
        g_perf_comp_ns += _tcomp - _tpoll;
        g_perf_sync_ns += _tsync - _tcomp;
        g_perf_pres_ns += _tpres - _tsync;
        g_perf_frame_ns += _tpres - _tp0;
        g_perf_dmg_px += (uint32_t)sum_area;
        g_perf_frames++;
        nsh_perf_log();
        if (frame_start_ms >= 0) {
            c->next_frame_ms =
                frame_start_ms + (long)frame_interval;
        }
    }
    if (frame_deferred) {
        return;
    }
    nsh_emit_frame_done(c);
    if (c->screenshot_pending) {
        c->screenshot_pending = false;
        int rc = xclient_window_screenshot(c->xwin,
                                           XCLIENT_SCREENSHOT_DEFAULT_PATH);
        char line[128];
        int n;
        if (rc == 0) {
            n = snprintf(line, sizeof(line),
                         "[nsh] screenshot %s %ux%u\n",
                         XCLIENT_SCREENSHOT_DEFAULT_PATH,
                         xclient_window_buffer_width(c->xwin),
                         xclient_window_buffer_height(c->xwin));
        } else {
            n = snprintf(line, sizeof(line),
                         "[nsh] screenshot failed rc=%d\n", rc);
        }
        if (n > 0) {
            oa_write(1, line, (unsigned long)n);
        }
    }
}

/* ---- focus, stacking and window state ------------------------------------ */

static void nsh_win_send_configure(nsh_win_t *w) {
    if (!w || !w->conn) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_WIN_CONFIGURE;
    ev.win_id = w->id;
    ev.i0 = w->x;
    ev.i1 = w->y;
    ev.i2 = w->w;
    ev.i3 = w->h;
    ev.u0 = w->state;
    ev.u1 = w->flags;
    ev.u2 = w->epoch;
    nsh_push_event(w->conn, &ev);
}

static void nsh_win_send_simple(nsh_win_t *w, uint16_t kind, uint32_t value) {
    if (!w || !w->conn) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = kind;
    ev.win_id = w->id;
    ev.u0 = value;
    nsh_push_event(w->conn, &ev);
}

static void nsh_win_emit_state(nsh_win_t *w) {
    if (!w || !w->conn) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_WIN_STATE;
    ev.win_id = w->id;
    ev.u0 = w->state;
    ev.u1 = w->epoch;
    nsh_push_event(w->conn, &ev);
}

static void nsh_focus_set(nsh_conn_t *c, nsh_win_t *w) {
    if (!c) return;
    if (w) {
        if (!w->used || !w->mapped) return;
        if (w->flags & DESK_WIN_FLAG_NO_FOCUS) return;
    }
    nsh_win_t *old = nsh_find_win(c->focus_win_id);
    if (old == w && (w == NULL || w->focused)) return;
    if (old) {
        old->focused = false;
        nsh_win_send_simple(old, DESK_EVT_WIN_FOCUS_OUT, 0);
    }
    c->focus_win_id = w ? w->id : 0;
    if (w) {
        w->focused = true;
        nsh_win_send_simple(w, DESK_EVT_WIN_FOCUS_IN, 0);
    }
    if (old) nsh_damage_win(c, old);
    if (w) nsh_damage_win(c, w);
    nsh_win_info_changed(c);
}

static void nsh_focus_next(nsh_conn_t *c) {
    nsh_win_t *best = NULL;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *w = &c->wins[i];
        if (!w->used || !w->mapped) continue;
        if (w->flags & DESK_WIN_FLAG_NO_FOCUS) continue;
        if (w->type != DESK_WIN_TYPE_NORMAL &&
            w->type != DESK_WIN_TYPE_DIALOG)
            continue;
        if (!best || nsh_win_layer(w) > nsh_win_layer(best) ||
            (nsh_win_layer(w) == nsh_win_layer(best) && w->z > best->z))
            best = w;
    }
    nsh_focus_set(c, best);
}

static void nsh_win_raise(nsh_conn_t *c, nsh_win_t *w) {
    if (!c || !w || !w->used) return;
    uint32_t wl = nsh_win_layer(w);
    bool top = true;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *o = &c->wins[i];
        if (o == w || !o->used || !o->mapped) continue;
        if (nsh_win_layer(o) == wl && o->z >= w->z) {
            top = false;
            break;
        }
    }
    if (!top) {
        nsh_damage_win(c, w);
        w->z = ++c->next_z;
        nsh_win_info_changed(c);
    }
}

static nsh_rect_t nsh_work_area(nsh_conn_t *c) {
    int32_t s_x = 0, s_y = 0; /* safe rect is the full display */
    int32_t l = s_x, t = s_y;
    int32_t r = s_x + (int32_t)c->width, b = s_y + (int32_t)c->height;
    int32_t cx = s_x + (int32_t)c->width / 2;
    int32_t cy = s_y + (int32_t)c->height / 2;
    bool any_explicit_top = false;

    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *p = &c->wins[i];
        if (!p->used || !p->mapped || p->type != DESK_WIN_TYPE_PANEL)
            continue;
        if (p->strut_edge != DESK_EDGE_NONE && p->strut_size > 0) {
            if (p->strut_edge == DESK_EDGE_TOP) {
                any_explicit_top = true;
                if (s_y + p->strut_size > t) t = s_y + p->strut_size;
            } else if (p->strut_edge == DESK_EDGE_BOTTOM) {
                if (s_y + (int32_t)c->height - p->strut_size < b)
                    b = s_y + (int32_t)c->height - p->strut_size;
            } else if (p->strut_edge == DESK_EDGE_LEFT) {
                if (s_x + p->strut_size > l) l = s_x + p->strut_size;
            } else if (p->strut_edge == DESK_EDGE_RIGHT) {
                if (s_x + (int32_t)c->width - p->strut_size < r)
                    r = s_x + (int32_t)c->width - p->strut_size;
            }
            continue;
        }
        int32_t px0 = p->x, py0 = p->y;
        int32_t px1 = p->x + p->w, py1 = p->y + p->h;
        if (px1 <= l || px0 >= r || py1 <= t || py0 >= b) continue;
        int32_t pcx = (px0 + px1) / 2;
        int32_t pcy = (py0 + py1) / 2;
        bool spans_x = (px0 <= cx && px1 >= cx);
        bool spans_y = (py0 <= cy && py1 >= cy);
        if (spans_x) {
            if (pcy < cy) {
                if (py1 > t) t = py1;
            } else {
                if (py0 < b) b = py0;
            }
        } else if (spans_y) {
            if (pcx < cx) {
                if (px1 > l) l = px1;
            } else {
                if (px0 < r) r = px0;
            }
        }
    }
    if (!any_explicit_top && t == s_y &&
        (int32_t)c->height > 2 * g_th.menubar_h)
        t = s_y + g_th.menubar_h;
    if (r - l < 200) {
        l = s_x;
        r = s_x + (int32_t)c->width;
    }
    if (b - t < 200) {
        t = s_y;
        b = s_y + (int32_t)c->height;
    }
    nsh_rect_t out = {l, t, r - l, b - t};
    return out;
}

static uint32_t nsh_eff_flags(uint32_t type, uint32_t req) {
    uint32_t f = req & DESK_WIN_FLAG_CLIENT_MASK;
    if (type == DESK_WIN_TYPE_DESKTOP || type == DESK_WIN_TYPE_PANEL ||
        type == DESK_WIN_TYPE_TOOLTIP ||
        type == DESK_WIN_TYPE_NOTIFICATION) {
        f &= ~(DESK_WIN_FLAG_DECORATED | DESK_WIN_FLAG_RESIZABLE |
               DESK_WIN_FLAG_MAXIMIZABLE | DESK_WIN_FLAG_MINIMIZABLE);
        f |= DESK_WIN_FLAG_NO_FOCUS;
    }
    return f;
}

static void nsh_place_new_window(nsh_conn_t *c, nsh_win_t *w, int32_t rx,
                                 int32_t ry, uint32_t req_flags) {
    nsh_rect_t wa = nsh_work_area(c);
    int32_t x = 0, y = 0;
    bool fixed = (req_flags & DESK_WIN_FLAG_POSITION_FIXED) != 0;
    /* Fit ordinary windows into the work area on small displays.  The
     * upstream TSX apps assume larger desktop sizes; clamping here and
     * returning the fitted size in the configure reply lets their flex
     * layouts reflow instead of running off-screen. */
    if (w->type == DESK_WIN_TYPE_NORMAL ||
        w->type == DESK_WIN_TYPE_DIALOG) {
        int32_t padx = nsh_is_decorated(w) ? WIN_BORDER : 0;
        int32_t padtop = nsh_is_decorated(w) ? TITLE_H : 0;
        int32_t padbot = nsh_is_decorated(w) ? WIN_BORDER : 0;
        int32_t max_w = wa.w - 2 * padx;
        int32_t max_h = wa.h - padtop - padbot;
        if (max_w < 1) max_w = 1;
        if (max_h < 1) max_h = 1;
        if (w->w > max_w) w->w = max_w;
        if (w->h > max_h) w->h = max_h;
    }
    if (w->type == DESK_WIN_TYPE_DESKTOP) {
        x = 0;
        y = 0;
    } else if (w->type == DESK_WIN_TYPE_PANEL) {
        if (fixed) {
            x = rx;
            y = ry;
        } else {
            x = ((int32_t)c->width - w->w) / 2;
            y = 0;
        }
    } else if ((w->type == DESK_WIN_TYPE_POPUP ||
                w->type == DESK_WIN_TYPE_TOOLTIP) &&
               fixed) {
        x = rx;
        y = ry;
    } else if (w->type == DESK_WIN_TYPE_NOTIFICATION) {
        x = (int32_t)c->width - w->w - 16;
        y = 16;
    } else if (fixed) {
        x = rx;
        y = ry;
    } else if (w->type == DESK_WIN_TYPE_DIALOG) {
        int32_t padtop = nsh_is_decorated(w) ? TITLE_H : 0;
        x = wa.x + (wa.w - w->w) / 2;
        y = wa.y + padtop + (wa.h - padtop - w->h) / 2;
    } else {
        int cascade = 0;
        for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
            nsh_win_t *o = &c->wins[i];
            if (o->used && o->mapped &&
                (o->type == DESK_WIN_TYPE_NORMAL ||
                 o->type == DESK_WIN_TYPE_DIALOG))
                cascade++;
        }
        int idx = cascade % 4;
        int col = idx % 2;
        int row = (idx / 2) % 2;
        x = wa.x + (wa.w / 4) * (col == 0 ? 1 : 3) - w->w / 2;
        y = wa.y + wa.h / 6 + col * 40 + row * 90;
    }
    if (w->type != DESK_WIN_TYPE_DESKTOP) {
        int32_t padx = nsh_is_decorated(w) ? WIN_BORDER : 0;
        int32_t padtop = nsh_is_decorated(w) ? TITLE_H : 0;
        int32_t padbot = nsh_is_decorated(w) ? WIN_BORDER : 0;
        /* Panels (menu bar, Dock) are clamped to the safe display rect, not
         * the work area reserved around other panels. */
        int32_t lim_x = wa.x, lim_y = wa.y, lim_w = wa.w, lim_h = wa.h;
        if (w->type == DESK_WIN_TYPE_PANEL) {
            lim_x = 0;
            lim_y = 0;
            lim_w = (int32_t)c->width;
            lim_h = (int32_t)c->height;
        }
        int32_t fx0 = lim_x + padx;
        int32_t fx1 = lim_x + lim_w - w->w - padx;
        int32_t fy0 = lim_y + padtop;
        int32_t fy1 = lim_y + lim_h - w->h - padbot;
        if (fx1 >= fx0) x = nsh_clamp(x, fx0, fx1);
        else x = fx0;
        if (fy1 >= fy0) y = nsh_clamp(y, fy0, fy1);
        else y = fy0;
    }
    if (w->type == DESK_WIN_TYPE_DESKTOP) {
        x = 0;
        y = 0;
    }
    w->x = x;
    w->y = y;
}

static void nsh_apply_maximized_geom(nsh_conn_t *c, nsh_win_t *w) {
    nsh_rect_t wa = nsh_work_area(c);
    int32_t padx = nsh_is_decorated(w) ? WIN_BORDER : 0;
    int32_t padtop = nsh_is_decorated(w) ? TITLE_H : 0;
    int32_t padbot = nsh_is_decorated(w) ? WIN_BORDER : 0;
    w->x = wa.x + padx;
    w->y = wa.y + padtop;
    w->w = nsh_max(1, wa.w - 2 * padx);
    w->h = nsh_max(1, wa.h - padtop - padbot);
}

static void nsh_apply_fullscreen_geom(nsh_conn_t *c, nsh_win_t *w) {
    w->x = 0;
    w->y = 0;
    w->w = (int32_t)c->width;
    w->h = (int32_t)c->height;
}

static void nsh_save_normal_geom(nsh_win_t *w) {
    w->normal_x = w->x;
    w->normal_y = w->y;
    w->normal_w = w->w;
    w->normal_h = w->h;
    w->has_normal = true;
}

static void nsh_restore_normal_geom(nsh_win_t *w) {
    if (w->has_normal) {
        w->x = w->normal_x;
        w->y = w->normal_y;
        w->w = w->normal_w;
        w->h = w->normal_h;
    }
}

static int32_t nsh_change_state(nsh_win_t *w, uint32_t req) {
    if (!w || !w->used) return DESK_ERR_NOSUCH;
    if (req > DESK_WIN_STATE_FULLSCREEN) return DESK_ERR_INVAL;
    if (w->state == req) return DESK_OK;
    nsh_conn_t *c = w->conn;

    nsh_damage_win(c, w);
    if (req == DESK_WIN_STATE_MINIMIZED) {
        w->prev_state = w->state;
        w->state = DESK_WIN_STATE_MINIMIZED;
        bool had_focus = (w->focused || c->focus_win_id == w->id);
        w->mapped = false;
        w->epoch++;
        if (had_focus) {
            w->focused = false;
            nsh_win_send_simple(w, DESK_EVT_WIN_FOCUS_OUT, 0);
            if (c->focus_win_id == w->id) c->focus_win_id = 0;
        }
        if (c->ptr_win_id == w->id) c->ptr_win_id = 0;
        if (c->grab_win_id == w->id) c->grab_win_id = 0;
        if (c->press_win_id == w->id) c->press_win_id = 0;
        nsh_win_emit_state(w);
        nsh_win_send_configure(w);
        nsh_win_info_changed(c);
        if (had_focus) nsh_focus_next(c);
        nsh_damage_all(c);
        return DESK_OK;
    }

    if (w->state == DESK_WIN_STATE_MINIMIZED) {
        w->mapped = true;
        uint32_t target = (req == DESK_WIN_STATE_NORMAL) ? w->prev_state
                                                         : req;
        if (target == DESK_WIN_STATE_MAXIMIZED) {
            w->state = DESK_WIN_STATE_MAXIMIZED;
            nsh_apply_maximized_geom(c, w);
        } else if (target == DESK_WIN_STATE_FULLSCREEN) {
            w->state = DESK_WIN_STATE_FULLSCREEN;
            nsh_apply_fullscreen_geom(c, w);
        } else {
            w->state = DESK_WIN_STATE_NORMAL;
            nsh_restore_normal_geom(w);
        }
    } else if (req == DESK_WIN_STATE_MAXIMIZED) {
        if (w->state == DESK_WIN_STATE_NORMAL) nsh_save_normal_geom(w);
        w->state = DESK_WIN_STATE_MAXIMIZED;
        w->mapped = true;
        nsh_apply_maximized_geom(c, w);
    } else if (req == DESK_WIN_STATE_FULLSCREEN) {
        if (w->state == DESK_WIN_STATE_NORMAL) nsh_save_normal_geom(w);
        w->state = DESK_WIN_STATE_FULLSCREEN;
        w->mapped = true;
        nsh_apply_fullscreen_geom(c, w);
    } else {
        w->state = DESK_WIN_STATE_NORMAL;
        w->mapped = true;
        nsh_restore_normal_geom(w);
    }
    w->epoch++;
    nsh_win_raise(c, w);
    nsh_win_emit_state(w);
    nsh_win_send_configure(w);
    nsh_win_info_changed(c);
    if ((w->flags & DESK_WIN_FLAG_NO_FOCUS) == 0 &&
        (w->type == DESK_WIN_TYPE_NORMAL || w->type == DESK_WIN_TYPE_DIALOG))
        nsh_focus_set(c, w);
    nsh_damage_win(c, w);
    return DESK_OK;
}

/* ---- hit testing --------------------------------------------------------- */

typedef struct {
    nsh_win_t *win;
    int part;
    uint32_t edges;
} nsh_hit_t;

#define RESIZE_OUTER_PAD 5
#define RESIZE_INNER_PAD 4
#define RESIZE_CORNER_SZ 14

static bool nsh_can_border_resize(const nsh_win_t *w) {
    return w != NULL && nsh_is_decorated(w) &&
           w->state == DESK_WIN_STATE_NORMAL &&
           (w->flags & DESK_WIN_FLAG_RESIZABLE) != 0;
}

static uint32_t nsh_resize_edges_at(const nsh_win_t *w, int32_t x,
                                    int32_t y) {
    if (!nsh_can_border_resize(w)) return 0;
    nsh_rect_t outer;
    nsh_win_outer_rect(w, &outer);
    int32_t x0 = outer.x - RESIZE_OUTER_PAD;
    int32_t y0 = outer.y - RESIZE_OUTER_PAD;
    int32_t x1 = outer.x + outer.w + RESIZE_OUTER_PAD;
    int32_t y1 = outer.y + outer.h + RESIZE_OUTER_PAD;
    if (x < x0 || y < y0 || x >= x1 || y >= y1) return 0;
    bool on_left = x < outer.x + RESIZE_INNER_PAD;
    bool on_right = x >= outer.x + outer.w - RESIZE_INNER_PAD;
    bool on_top = y < outer.y + RESIZE_INNER_PAD;
    bool on_bottom = y >= outer.y + outer.h - RESIZE_INNER_PAD;
    if (!on_left && !on_right && !on_top && !on_bottom) return 0;
    uint32_t edges = 0;
    if (on_left) edges |= DESK_EDGE_LEFT;
    if (on_right) edges |= DESK_EDGE_RIGHT;
    if (on_top) edges |= DESK_EDGE_TOP;
    if (on_bottom) edges |= DESK_EDGE_BOTTOM;
    if (on_left || on_right) {
        if (y < outer.y + RESIZE_CORNER_SZ) edges |= DESK_EDGE_TOP;
        else if (y >= outer.y + outer.h - RESIZE_CORNER_SZ)
            edges |= DESK_EDGE_BOTTOM;
    }
    if (on_top || on_bottom) {
        if (x < outer.x + RESIZE_CORNER_SZ) edges |= DESK_EDGE_LEFT;
        else if (x >= outer.x + outer.w - RESIZE_CORNER_SZ)
            edges |= DESK_EDGE_RIGHT;
    }
    return edges;
}

static nsh_hit_t nsh_hit_at(nsh_conn_t *c, int32_t x, int32_t y) {
    nsh_hit_t res = {NULL, HIT_CONTENT, 0};
    nsh_win_t *cand[NSH_MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *w = &c->wins[i];
        if (!w->used || !w->mapped) continue;
        if (!nsh_find_surface(w->surface_id)) continue;
        nsh_rect_t outer;
        nsh_win_outer_rect(w, &outer);
        bool in_outer = nsh_is_decorated(w)
                            ? nsh_rr_contains(&outer, WIN_RADIUS, x, y)
                            : nsh_rect_contains(&outer, x, y);
        if (in_outer || nsh_resize_edges_at(w, x, y) != 0)
            cand[n++] = w;
    }
    for (int i = 1; i < n; i++) {
        nsh_win_t *key = cand[i];
        uint32_t kl = nsh_win_layer(key);
        int j = i - 1;
        while (j >= 0) {
            uint32_t jl = nsh_win_layer(cand[j]);
            if (jl > kl || (jl == kl && cand[j]->z >= key->z)) break;
            cand[j + 1] = cand[j];
            j--;
        }
        cand[j + 1] = key;
    }
    for (int i = 0; i < n; i++) {
        nsh_win_t *w = cand[i];
        if (nsh_is_decorated(w)) {
            for (int k = 0; k < 3; k++) {
                nsh_rect_t br;
                button_rect(w, k_tl_parts[k], &br);
                if (nsh_rect_contains(&br, x, y)) {
                    res.win = w;
                    res.part = k_tl_parts[k];
                    return res;
                }
            }
            uint32_t edges = nsh_resize_edges_at(w, x, y);
            if (edges != 0) {
                res.win = w;
                res.part = HIT_RESIZE;
                res.edges = edges;
                return res;
            }
            nsh_rect_t outer;
            nsh_win_outer_rect(w, &outer);
            if (!nsh_rr_contains(&outer, WIN_RADIUS, x, y)) continue;
            if (y < w->y) {
                res.win = w;
                res.part = HIT_TITLE;
                return res;
            }
        }
        nsh_rect_t content = {w->x, w->y, w->w, w->h};
        if (nsh_rect_contains(&content, x, y)) {
            res.win = w;
            res.part = HIT_CONTENT;
            return res;
        }
        res.win = w;
        res.part = HIT_TITLE;
        return res;
    }
    return res;
}

static nsh_win_t *nsh_pointer_target_at(nsh_conn_t *c, int32_t x,
                                        int32_t y) {
    nsh_hit_t h = nsh_hit_at(c, x, y);
    if (!h.win || h.part != HIT_CONTENT) return NULL;
    if (h.win->flags & DESK_WIN_FLAG_NO_INPUT) return NULL;
    return h.win;
}

static nsh_win_t *nsh_route_target(nsh_conn_t *c) {
    if (c->grab_win_id) {
        nsh_win_t *g = nsh_find_win(c->grab_win_id);
        if (g && g->used && g->mapped) return g;
        c->grab_win_id = 0;
    }
    return nsh_pointer_target_at(c, c->mouse_x, c->mouse_y);
}

static void nsh_pointer_send_enter(nsh_conn_t *c, nsh_win_t *w) {
    if (!w) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_POINTER_ENTER;
    ev.flags = DESK_EVT_FLAG_PHYSICAL;
    ev.win_id = w->id;
    ev.i0 = c->mouse_x;
    ev.i1 = c->mouse_y;
    nsh_push_event(c, &ev);
}

static void nsh_pointer_send_leave(nsh_conn_t *c, nsh_win_t *w) {
    if (!w) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_POINTER_LEAVE;
    ev.flags = DESK_EVT_FLAG_PHYSICAL;
    ev.win_id = w->id;
    nsh_push_event(c, &ev);
}

static void nsh_pointer_send_button(nsh_conn_t *c, nsh_win_t *w,
                                    uint32_t button) {
    if (!w) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_POINTER_BUTTON;
    ev.flags = DESK_EVT_FLAG_PHYSICAL;
    ev.win_id = w->id;
    ev.i0 = c->mouse_x;
    ev.i1 = c->mouse_y;
    ev.u0 = button;
    ev.u1 = c->buttons;
    ev.u2 = c->mods;
    nsh_push_event(c, &ev);
}

static void nsh_pointer_send_axis(nsh_conn_t *c, nsh_win_t *w,
                                  uint32_t axis, int32_t value) {
    if (!w) return;
    nsh_desk_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = DESK_EVT_POINTER_AXIS;
    ev.flags = DESK_EVT_FLAG_PHYSICAL;
    ev.win_id = w->id;
    ev.i0 = c->mouse_x;
    ev.i1 = c->mouse_y;
    ev.i2 = value;
    ev.u0 = axis;
    ev.u2 = c->mods;
    nsh_push_event(c, &ev);
}

static void nsh_pointer_update_hover(nsh_conn_t *c, bool send_motion,
                                     int32_t oldx, int32_t oldy) {
    nsh_win_t *target = nsh_route_target(c);
    if (target != nsh_find_win(c->ptr_win_id)) {
        nsh_win_t *old = nsh_find_win(c->ptr_win_id);
        if (old) nsh_pointer_send_leave(c, old);
        c->ptr_win_id = target ? target->id : 0;
        if (target) nsh_pointer_send_enter(c, target);
    }
    if (send_motion && target) {
        nsh_desk_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.kind = DESK_EVT_POINTER_MOTION;
        ev.flags = DESK_EVT_FLAG_PHYSICAL;
        ev.win_id = target->id;
        ev.i0 = c->mouse_x;
        ev.i1 = c->mouse_y;
        ev.i2 = c->mouse_x - oldx;
        ev.i3 = c->mouse_y - oldy;
        ev.u2 = c->mods;
        nsh_push_event(c, &ev);
    }
}

#define NSH_DRAG_MIN_VISIBLE 96

static void nsh_drag_bounds(const nsh_win_t *w, const nsh_rect_t *wa,
                            int32_t *minx, int32_t *maxx,
                            int32_t *miny, int32_t *maxy) {
    int32_t padx = nsh_is_decorated(w) ? WIN_BORDER : 0;
    int32_t outer_w = w->w + 2 * padx;
    int32_t full_minx = wa->x + padx;
    int32_t full_maxx = wa->x + wa->w - w->w - padx;
    if (full_maxx > full_minx) {
        *minx = full_minx;
        *maxx = full_maxx;
    } else {
        int32_t keep = outer_w < NSH_DRAG_MIN_VISIBLE
                           ? outer_w
                           : NSH_DRAG_MIN_VISIBLE;
        *minx = wa->x + keep - w->w - padx;
        *maxx = wa->x + wa->w - keep + padx;
    }
    if (nsh_is_decorated(w)) {
        /* Keep the titlebar reachable inside the work area; tall windows may
         * extend below the Dock so they can still be dragged vertically. */
        *miny = wa->y + TITLE_H;
        *maxy = wa->y + wa->h;
    } else {
        int32_t full_miny = wa->y;
        int32_t full_maxy = wa->y + wa->h - w->h;
        if (full_maxy > full_miny) {
            *miny = full_miny;
            *maxy = full_maxy;
        } else {
            *miny = wa->y;
            *maxy = wa->y + wa->h;
        }
    }
}

static uint32_t nsh_xbutton_to_desk(unsigned int b) {
    uint32_t out = 0;
    if (b & XCLIENT_BUTTON_LEFT) out |= DESK_BTN_LEFT;
    if (b & XCLIENT_BUTTON_MIDDLE) out |= DESK_BTN_MIDDLE;
    if (b & XCLIENT_BUTTON_RIGHT) out |= DESK_BTN_RIGHT;
    return out;
}

static void nsh_damage_title_hover(nsh_conn_t *c, int32_t x, int32_t y) {
    nsh_win_t *w = nsh_find_win(c->focus_win_id);
    if (!w || !w->mapped || !nsh_is_decorated(w)) return;
    if (y < w->y - TITLE_H || y >= w->y || x < w->x - WIN_BORDER ||
        x >= w->x + w->w + WIN_BORDER)
        return;
    nsh_damage_add(c, w->x - WIN_BORDER, w->y - TITLE_H,
                   w->w + 2 * WIN_BORDER, TITLE_H);
}

static void nsh_update_drag_resize(nsh_conn_t *c, int32_t oldx,
                                   int32_t oldy) {
    if (c->resize_win_id) {
        nsh_win_t *w = nsh_find_win(c->resize_win_id);
        if (!w || !w->used) {
            c->resize_win_id = 0;
            return;
        }
        nsh_rect_t wa = nsh_work_area(c);
        int32_t dx = c->mouse_x - c->resize_start_x;
        int32_t dy = c->mouse_y - c->resize_start_y;
        int32_t nx = c->resize_orig_x, ny = c->resize_orig_y;
        int32_t nw = c->resize_orig_w, nh = c->resize_orig_h;
        const int32_t min_w = 240, min_h = 160;
        int32_t padx = nsh_is_decorated(w) ? WIN_BORDER : 0;
        int32_t padt = nsh_is_decorated(w) ? TITLE_H : 0;
        int32_t padb = nsh_is_decorated(w) ? WIN_BORDER : 0;
        int32_t max_w = nsh_max(min_w, wa.w - 2 * padx);
        int32_t max_h = nsh_max(min_h, wa.h - padt - padb);
        if (c->resize_edges & DESK_EDGE_RIGHT)
            nw = nsh_clamp(c->resize_orig_w + dx, min_w,
                           nsh_max(min_w, wa.x + wa.w - padx - nx));
        if (c->resize_edges & DESK_EDGE_BOTTOM)
            nh = nsh_clamp(c->resize_orig_h + dy, min_h,
                           nsh_max(min_h, wa.y + wa.h - padb - ny));
        if (c->resize_edges & DESK_EDGE_LEFT) {
            int32_t min_nx = wa.x + padx;
            int32_t max_nx = c->resize_orig_x + c->resize_orig_w - min_w;
            nx = nsh_clamp(c->resize_orig_x + dx, min_nx, max_nx);
            nw = c->resize_orig_x + c->resize_orig_w - nx;
        }
        if (c->resize_edges & DESK_EDGE_TOP) {
            int32_t min_ny = wa.y + padt;
            int32_t max_ny = c->resize_orig_y + c->resize_orig_h - min_h;
            ny = nsh_clamp(c->resize_orig_y + dy, min_ny, max_ny);
            nh = c->resize_orig_y + c->resize_orig_h - ny;
        }
        if (nw > max_w) nw = max_w;
        if (nh > max_h) nh = max_h;
        if (nx != w->x || ny != w->y || nw != w->w || nh != w->h) {
            nsh_damage_win(c, w);
            w->x = nx;
            w->y = ny;
            w->w = nw;
            w->h = nh;
            nsh_save_normal_geom(w);
            w->epoch++;
            nsh_damage_win(c, w);
            uint64_t now = (uint64_t)oa_clock_ms();
            if (now - c->last_resize_cfg_ms >= 33u) {
                c->last_resize_cfg_ms = now;
                nsh_win_send_configure(w);
            }
        }
    } else if (c->drag_win_id) {
        nsh_win_t *w = nsh_find_win(c->drag_win_id);
        if (!w || !w->used) {
            c->drag_win_id = 0;
            return;
        }
        if (c->drag_from_max) {
            c->drag_from_max = false;
            int32_t old_outer_w = c->drag_max_outer_w;
            int32_t offx = c->drag_max_offx;
            int32_t offy = c->drag_max_offy;
            if (w->state == DESK_WIN_STATE_MAXIMIZED) {
                (void)nsh_change_state(w, DESK_WIN_STATE_NORMAL);
                int32_t new_outer_w = w->w + 2 * WIN_BORDER;
                int32_t relx = old_outer_w > 0
                                   ? (offx * new_outer_w) / old_outer_w
                                   : 0;
                nsh_rect_t wa = nsh_work_area(c);
                int32_t nx = c->mouse_x - relx + WIN_BORDER;
                int32_t ny = c->mouse_y + TITLE_H - offy;
                int32_t minx, maxx, miny, maxy;
                nsh_drag_bounds(w, &wa, &minx, &maxx, &miny, &maxy);
                w->x = nsh_clamp(nx, minx, maxx);
                w->y = nsh_clamp(ny, miny, maxy);
                nsh_save_normal_geom(w);
                w->epoch++;
                nsh_win_send_configure(w);
                nsh_win_info_changed(c);
            }
            c->drag_dx = c->mouse_x - w->x;
            c->drag_dy = c->mouse_y - w->y;
        }
        int32_t nx = c->mouse_x - c->drag_dx;
        int32_t ny = c->mouse_y - c->drag_dy;
        nsh_rect_t wa = nsh_work_area(c);
        int32_t minx, maxx, miny, maxy;
        nsh_drag_bounds(w, &wa, &minx, &maxx, &miny, &maxy);
        nx = nsh_clamp(nx, minx, maxx);
        ny = nsh_clamp(ny, miny, maxy);
        if (nx != w->x || ny != w->y) {
            nsh_damage_win(c, w);
            w->x = nx;
            w->y = ny;
            if (w->state == DESK_WIN_STATE_NORMAL) nsh_save_normal_geom(w);
            w->epoch++;
            nsh_win_send_configure(w);
            nsh_damage_win(c, w);
        }
    }
    (void)oldx;
    (void)oldy;
}

static void nsh_handle_pointer_button(nsh_conn_t *c, bool down,
                                      uint32_t raw_button) {
    uint32_t bit = nsh_xbutton_to_desk(raw_button);
    if (!bit) return;
    if (down) c->buttons |= bit;
    else c->buttons &= ~bit;

    if (c->grab_win_id) {
        nsh_win_t *gw = nsh_find_win(c->grab_win_id);
        if (gw && gw->used && gw->mapped) {
            if (nsh_find_win(c->ptr_win_id) != gw) {
                nsh_win_t *old = nsh_find_win(c->ptr_win_id);
                if (old) nsh_pointer_send_leave(c, old);
                c->ptr_win_id = gw->id;
                nsh_pointer_send_enter(c, gw);
            }
            nsh_pointer_send_button(c, gw, bit);
            return;
        }
        c->grab_win_id = 0;
    }

    if (down) {
        nsh_hit_t h = nsh_hit_at(c, c->mouse_x, c->mouse_y);
        if (!h.win) return;
        nsh_win_t *w = h.win;
        if (h.part != HIT_CONTENT) {
            if ((w->flags & DESK_WIN_FLAG_NO_FOCUS) == 0)
                nsh_focus_set(c, w);
            nsh_win_raise(c, w);
            c->wm_button_down = true;
            c->press_win_id = 0;
            if (h.part == HIT_CLOSE) {
                nsh_win_send_simple(w, DESK_EVT_WIN_CLOSE,
                                    DESK_WIN_CLOSE_USER);
                c->last_title_win_id = 0;
            } else if (h.part == HIT_MAXIMIZE) {
                if (w->flags & DESK_WIN_FLAG_MAXIMIZABLE) {
                    uint32_t target =
                        (w->state == DESK_WIN_STATE_MAXIMIZED)
                            ? DESK_WIN_STATE_NORMAL
                            : DESK_WIN_STATE_MAXIMIZED;
                    (void)nsh_change_state(w, target);
                    c->last_title_win_id = 0;
                }
            } else if (h.part == HIT_MINIMIZE) {
                if (w->flags & DESK_WIN_FLAG_MINIMIZABLE) {
                    (void)nsh_change_state(w, DESK_WIN_STATE_MINIMIZED);
                    c->last_title_win_id = 0;
                }
            } else if (h.part == HIT_RESIZE) {
                c->last_title_win_id = 0;
                if (bit == DESK_BTN_LEFT && nsh_can_border_resize(w) &&
                    h.edges != 0) {
                    c->drag_win_id = 0;
                    c->resize_win_id = w->id;
                    c->resize_edges = h.edges;
                    c->resize_start_x = c->mouse_x;
                    c->resize_start_y = c->mouse_y;
                    c->resize_orig_x = w->x;
                    c->resize_orig_y = w->y;
                    c->resize_orig_w = w->w;
                    c->resize_orig_h = w->h;
                    c->last_resize_cfg_ms = (uint64_t)oa_clock_ms();
                }
            } else if (h.part == HIT_TITLE) {
                uint64_t now = (uint64_t)oa_clock_ms();
                bool dbl =
                    bit == DESK_BTN_LEFT && c->last_title_win_id == w->id &&
                    now - c->last_title_click_ms <= 400u &&
                    abs(c->mouse_x - c->last_title_click_x) <= 8 &&
                    abs(c->mouse_y - c->last_title_click_y) <= 8;
                if (dbl) {
                    if (w->flags & DESK_WIN_FLAG_MAXIMIZABLE) {
                        uint32_t target =
                            (w->state == DESK_WIN_STATE_MAXIMIZED)
                                ? DESK_WIN_STATE_NORMAL
                                : DESK_WIN_STATE_MAXIMIZED;
                        (void)nsh_change_state(w, target);
                    }
                    c->last_title_win_id = 0;
                    c->drag_win_id = 0;
                } else {
                    c->last_title_win_id = w->id;
                    c->last_title_click_ms = (uint32_t)now;
                    c->last_title_click_x = c->mouse_x;
                    c->last_title_click_y = c->mouse_y;
                    if (bit == DESK_BTN_LEFT) {
                        c->drag_win_id = w->id;
                        c->drag_dx = c->mouse_x - w->x;
                        c->drag_dy = c->mouse_y - w->y;
                        c->drag_from_max =
                            (w->state == DESK_WIN_STATE_MAXIMIZED);
                        if (c->drag_from_max) {
                            c->drag_max_outer_w = w->w + 2 * WIN_BORDER;
                            c->drag_max_offx = nsh_clamp(
                                c->mouse_x - (w->x - WIN_BORDER), 0,
                                nsh_max(0, c->drag_max_outer_w - 1));
                            c->drag_max_offy = nsh_clamp(
                                c->mouse_y - (w->y - TITLE_H), 0,
                                TITLE_H - 1);
                        }
                    }
                }
            }
            nsh_damage_win(c, w);
        } else {
            if ((w->flags & DESK_WIN_FLAG_NO_FOCUS) == 0)
                nsh_focus_set(c, w);
            nsh_win_raise(c, w);
            if (nsh_find_win(c->ptr_win_id) != w) {
                nsh_win_t *old = nsh_find_win(c->ptr_win_id);
                if (old) nsh_pointer_send_leave(c, old);
                c->ptr_win_id = w->id;
                nsh_pointer_send_enter(c, w);
            }
            c->press_win_id = w->id;
            nsh_pointer_send_button(c, w, bit);
        }
    } else {
        if (c->wm_button_down) {
            if (c->drag_win_id) {
                nsh_win_t *w = nsh_find_win(c->drag_win_id);
                if (w) {
                    w->epoch++;
                    nsh_win_send_configure(w);
                    nsh_win_info_changed(c);
                }
            }
            if (c->resize_win_id) {
                nsh_win_t *w = nsh_find_win(c->resize_win_id);
                if (w) {
                    w->epoch++;
                    nsh_win_send_configure(w);
                    nsh_win_info_changed(c);
                }
            }
            c->wm_button_down = false;
            c->drag_win_id = 0;
            c->drag_from_max = false;
            c->resize_win_id = 0;
            c->resize_edges = 0;
        } else {
            nsh_win_t *target = nsh_find_win(c->press_win_id);
            if (!target) target = nsh_pointer_target_at(c, c->mouse_x,
                                                        c->mouse_y);
            if (target) nsh_pointer_send_button(c, target, bit);
            c->press_win_id = 0;
        }
    }
}

/* ---- keyboard translation (xserver legacy code -> USB HID usages) -------- */

static uint32_t nsh_ascii_to_hid(uint8_t c) {
    if (c >= 'a' && c <= 'z') return DESK_KEY_A + (uint32_t)(c - 'a');
    if (c >= 'A' && c <= 'Z') return DESK_KEY_A + (uint32_t)(c - 'A');
    if (c >= '1' && c <= '9') return DESK_KEY_1 + (uint32_t)(c - '1');
    if (c == '0') return DESK_KEY_0;
    switch (c) {
        case '-': return DESK_KEY_MINUS;
        case '=': return DESK_KEY_EQUAL;
        case '[': return DESK_KEY_LEFTBRACE;
        case ']': return DESK_KEY_RIGHTBRACE;
        case '\\': return DESK_KEY_BACKSLASH;
        case ';': return DESK_KEY_SEMICOLON;
        case '\'': return DESK_KEY_APOSTROPHE;
        case '`': return DESK_KEY_GRAVE;
        case ',': return DESK_KEY_COMMA;
        case '.': return DESK_KEY_DOT;
        case '/': return DESK_KEY_SLASH;
        case ' ': return DESK_KEY_SPACE;
        case '\r':
        case '\n': return DESK_KEY_ENTER;
        case 0x1B: return DESK_KEY_ESC;
        case 0x7F:
        case 0x08: return DESK_KEY_BACKSPACE;
        case '\t': return DESK_KEY_TAB;
        case '!': return DESK_KEY_1;
        case '@': return DESK_KEY_2;
        case '#': return DESK_KEY_3;
        case '$': return DESK_KEY_4;
        case '%': return DESK_KEY_5;
        case '^': return DESK_KEY_6;
        case '&': return DESK_KEY_7;
        case '*': return DESK_KEY_8;
        case '(': return DESK_KEY_9;
        case ')': return DESK_KEY_0;
        case '_': return DESK_KEY_MINUS;
        case '+': return DESK_KEY_EQUAL;
        case '{': return DESK_KEY_LEFTBRACE;
        case '}': return DESK_KEY_RIGHTBRACE;
        case '|': return DESK_KEY_BACKSLASH;
        case ':': return DESK_KEY_SEMICOLON;
        case '"': return DESK_KEY_APOSTROPHE;
        case '~': return DESK_KEY_GRAVE;
        case '<': return DESK_KEY_COMMA;
        case '>': return DESK_KEY_DOT;
        case '?': return DESK_KEY_SLASH;
        default: return 0;
    }
}

static void nsh_handle_key_event(nsh_conn_t *c, const xclient_event_t *ev) {
    bool down = (ev->type == XCLIENT_EVENT_KEY_DOWN) ||
                (ev->type != XCLIENT_EVENT_KEY_UP && ev->pressed);
    uint8_t key = (uint8_t)ev->keycode;
    uint32_t hid = 0;
    uint32_t modbit = 0;

    if (key == 0x10) {
        hid = DESK_KEY_LEFTSHIFT;
        modbit = DESK_MOD_SHIFT;
    } else if (key == 0x11) {
        hid = DESK_KEY_LEFTCTRL;
        modbit = DESK_MOD_CTRL;
    } else if (key == 0x12) {
        hid = DESK_KEY_LEFTALT;
        modbit = DESK_MOD_ALT;
    } else if (key == 0x14) {
        hid = DESK_KEY_LEFTMETA;
        modbit = DESK_MOD_META;
    }
    if (modbit) {
        if (down) c->mods |= modbit;
        else c->mods &= ~modbit;
    } else {
        bool upper_letter = (c->mods & DESK_MOD_SHIFT) && key >= 'A' &&
                            key <= 'Z';
        if (!upper_letter) {
            switch (key) {
                case 0x4D: hid = DESK_KEY_RIGHT; break;
                case 0x4B: hid = DESK_KEY_LEFT; break;
                case 0x50: hid = DESK_KEY_DOWN; break;
                case 0x48: hid = DESK_KEY_UP; break;
                case 0x47: hid = DESK_KEY_HOME; break;
                case 0x49: hid = DESK_KEY_PAGEUP; break;
                case 0x4F: hid = DESK_KEY_END; break;
                case 0x51: hid = DESK_KEY_PAGEDOWN; break;
                case 0x52: hid = DESK_KEY_INSERT; break;
                case 0x53: hid = DESK_KEY_DELETE; break;
                default: break;
            }
        }
        if (hid == 0) hid = nsh_ascii_to_hid(key);
    }
    if (hid == 0) return;
    nsh_win_t *f = nsh_find_win(c->focus_win_id);
    if (!f || !f->used || !f->mapped) return;
    nsh_desk_event_t out;
    memset(&out, 0, sizeof(out));
    out.kind = down ? DESK_EVT_KEY_PRESS : DESK_EVT_KEY_RELEASE;
    out.flags = DESK_EVT_FLAG_PHYSICAL;
    out.win_id = f->id;
    out.u0 = hid;
    out.u2 = c->mods;
    nsh_push_event(c, &out);
}

static void nsh_handle_xclient_event(nsh_conn_t *c, const xclient_event_t *ev) {
    switch (ev->type) {
        case XCLIENT_EVENT_MOUSE_MOVE: {
            int32_t oldx = c->mouse_x, oldy = c->mouse_y;
            c->mouse_x = ev->x;
            c->mouse_y = ev->y;
            nsh_update_drag_resize(c, oldx, oldy);
            nsh_pointer_update_hover(c, true, oldx, oldy);
            nsh_damage_title_hover(c, oldx, oldy);
            nsh_damage_title_hover(c, c->mouse_x, c->mouse_y);
            break;
        }
        case XCLIENT_EVENT_MOUSE_DOWN:
        case XCLIENT_EVENT_MOUSE_UP: {
            int32_t oldx = c->mouse_x, oldy = c->mouse_y;
            c->mouse_x = ev->x;
            c->mouse_y = ev->y;
            nsh_pointer_update_hover(c, false, oldx, oldy);
            bool down = ev->type == XCLIENT_EVENT_MOUSE_DOWN;
            uint32_t raw = ev->button;
            if (raw == 0 && !(c->buttons)) raw = XCLIENT_BUTTON_LEFT;
            nsh_handle_pointer_button(c, down, raw);
            break;
        }
        case XCLIENT_EVENT_MOUSE_WHEEL: {
            c->mouse_x = ev->x;
            c->mouse_y = ev->y;
            nsh_win_t *target = nsh_route_target(c);
            int32_t value = ev->wheel > 0 ? DESK_AXIS_UNIT : -DESK_AXIS_UNIT;
            if (ev->wheel == 0) break;
            nsh_pointer_send_axis(c, target, DESK_AXIS_VERTICAL, value);
            break;
        }
        case XCLIENT_EVENT_KEY_DOWN:
        case XCLIENT_EVENT_KEY_UP:
            if (ev->keycode == 0x46U || ev->keycode == 0x45U ||
                ev->keycode == 0x44U) {
                /* HID PrintScreen (0x46) / F12 (0x45) / F11 (0x44, used as
                 * the PrtSc key on some laptop keyboards): capture the NSH
                 * root window buffer through the xclient screenshot helper. */
                bool down = (ev->type == XCLIENT_EVENT_KEY_DOWN) ||
                            (ev->type != XCLIENT_EVENT_KEY_UP && ev->pressed);
                if (down) {
                    c->screenshot_pending = true;
                }
                break;
            }
            nsh_handle_key_event(c, ev);
            break;
        case XCLIENT_EVENT_RESIZE:
        case XCLIENT_EVENT_MAXIMIZE:
        case XCLIENT_EVENT_RESTORE:
            if (ev->width > 0 && ev->height > 0 &&
                (ev->width != c->width || ev->height != c->height)) {
                c->width = ev->width;
                c->height = ev->height;
                c->buf_w = nsh_buf_dim(c->width, c->scale_x1000);
                c->buf_h = nsh_buf_dim(c->height, c->scale_x1000);
                c->stride = c->buf_w * 4u;
                nsh_damage_all(c);
                nsh_desk_event_t out;
                memset(&out, 0, sizeof(out));
                out.kind = DESK_EVT_DISPLAY_CHANGED;
                nsh_push_event(c, &out);
            }
            break;
        default:
            break;
    }
}

static void nsh_poll_xclient(nsh_conn_t *c) {
    if (!c || !c->xwin_ready) return;
    xclient_event_t evs[2];
    for (int i = 0; i < 64;) {
        g_perf_poll_calls++;
        int rc = xclient_poll_events(c->xwin, evs, 2);
        if (rc <= 0) break;
        for (int j = 0; j < rc && i < 64; j++, i++) {
            g_perf_poll_events++;
            nsh_handle_xclient_event(c, &evs[j]);
        }
        /* A short batch means the server queue is empty; avoid an extra
         * synchronous IPC round trip just to confirm it. */
        if (rc < 2) break;
    }
}

/* ---- theme hot reload ---------------------------------------------------- */

static void nsh_theme_check_reload_at(nsh_conn_t *c, long now) {
    if (!c) return;
    if (now >= 0) {
        if (c->last_theme_check_ms != 0 &&
            (uint64_t)now - c->last_theme_check_ms < 2000u)
            return;
        c->last_theme_check_ms = (uint64_t)now;
    }
    int len = 0;
    char *txt = desk_read_text_file("/etc/desk/theme.json", &len);
    if (!txt) {
        /* Root filesystem unavailable (for example the SD card was removed):
         * keep the current theme instead of treating the missing file as an
         * empty theme and forcing a full-screen redraw. */
        return;
    }
    uint32_t hash = nsh_hash_bytes(txt, (unsigned long)len);
    free(txt);
    if (hash == g_theme_hash) return;
    g_theme_hash = hash;
    dui_theme_load_default();
    nsh_theme_apply_tokens();
    if (c->used) {
        nsh_damage_all(c);
        for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
            if (c->wins[i].used && c->wins[i].mapped)
                nsh_win_info_changed(c);
        }
    }
}

static void nsh_theme_check_reload(nsh_conn_t *c) {
    nsh_theme_check_reload_at(c, oa_clock_ms());
}

/* ---- logging, timing, connection ----------------------------------------- */

void ewok_klog_write(const uint8_t *ptr, size_t len) {
    if (!ptr || len == 0) return;
    oa_write(1, ptr, (unsigned long)len);
}

uint64_t ewok_time_us(void) {
    long ms = oa_clock_ms();
    if (ms < 0) ms = 0;
    return (uint64_t)ms * 1000u;
}

void ewok_sleep_ms(uint32_t ms) {
    if (ms == 0) return;
    long start = oa_clock_ms();
    if (start < 0) {
        mk_sleep(ms);
        return;
    }
    for (;;) {
        long now = oa_clock_ms();
        if (now < 0 || (uint64_t)(now - start) >= ms) break;
        long rem = (long)ms - (now - start);
        mk_sleep(rem > 8 ? 8 : (unsigned long)rem);
    }
}

void *ewok_desk_connect(const char *dev_path) {
    (void)dev_path;
    nsh_conn_t *c = (nsh_conn_t *)calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->gpu_dev = -1;
    nsh_theme_reload(true);
    if (xclient_connect() != 0) {
        free(c);
        return NULL;
    }
    xclient_display_info_t dinfo;
    memset(&dinfo, 0, sizeof(dinfo));
    if (xclient_display_info(&dinfo) != 0 || dinfo.logical_w == 0 ||
        dinfo.logical_h == 0) {
        dinfo.logical_w = 1024;
        dinfo.logical_h = 768;
        dinfo.scale_x1000 = XCLIENT_SCALE_ONE;
    }
    if (dinfo.scale_x1000 < 500u ||
        dinfo.scale_x1000 > XCLIENT_MAX_BUFFER_SCALE) {
        dinfo.scale_x1000 = XCLIENT_SCALE_ONE;
    }
    g_output_scale_x1000 = dinfo.scale_x1000;
    int gpu_ready = nsh_gpu_open(c) == 0;
    unsigned int win_flags =
        gpu_ready ? XCLIENT_WINDOW_FLAG_GPU_COMPAT : 0U;
    xclient_window_t win = 0;
    for (int attempt = 0; attempt < 20 && win == 0; attempt++) {
        win = xclient_window_create_hidpi_ex(
            0, 0, dinfo.logical_w, dinfo.logical_h, dinfo.scale_x1000,
            win_flags, "EwokOS NSH");
        if (win == 0) mk_sleep(50);
    }
    if (win == 0) {
        nsh_gpu_close(c);
        free(c);
        return NULL;
    }
    c->xwin = win;
    c->width = dinfo.logical_w;
    c->height = dinfo.logical_h;
    c->scale_x1000 = dinfo.scale_x1000;
    (void)xclient_window_set_fullscreen(win, 1);
    uint32_t dw = 0, dh = 0;
    for (int i = 0; i < 32; i++) {
        xclient_event_t ev;
        int rc = xclient_poll_event(win, &ev);
        if (rc <= 0) break;
        if ((ev.type == XCLIENT_EVENT_RESIZE ||
             ev.type == XCLIENT_EVENT_MAXIMIZE ||
             ev.type == XCLIENT_EVENT_RESTORE) &&
            ev.width > 0 && ev.height > 0) {
            dw = ev.width;
            dh = ev.height;
        }
    }
    if (dw == 0 || dh == 0) {
        dw = xclient_window_width(win);
        dh = xclient_window_height(win);
    }
    if (dw == 0 || dh == 0) {
        dw = dinfo.logical_w;
        dh = dinfo.logical_h;
    }
    c->width = dw;
    c->height = dh;
    c->scale_x1000 = xclient_window_buffer_scale(win);
    if (c->scale_x1000 < 500u) c->scale_x1000 = dinfo.scale_x1000;
    c->buf_w = xclient_window_buffer_width(win);
    c->buf_h = xclient_window_buffer_height(win);
    c->stride = xclient_window_stride(win);
    if (c->buf_w == 0 || c->buf_h == 0) {
        c->buf_w = nsh_buf_dim(c->width, c->scale_x1000);
        c->buf_h = nsh_buf_dim(c->height, c->scale_x1000);
        c->stride = c->buf_w * 4u;
    }
    c->fb = (uint32_t *)xclient_window_framebuffer(win);
    c->xwin_ready = c->fb != NULL;
    if (gpu_ready) {
        if (nsh_gpu_bind_fb(c) != 0) {
            nsh_gpu_close(c);
        } else {
            c->gpu_retry = 1;
        }
    }
    c->next_surface_id = 0;
    c->next_win_id = 0;
    c->next_z = 0;
    c->next_frame_id = 0;
    c->mouse_x = (int32_t)dw / 2;
    c->mouse_y = (int32_t)dh / 2;
    c->prev_mouse_x = c->mouse_x;
    c->prev_mouse_y = c->mouse_y;
    c->used = true;
    g_conn = c;
    nsh_theme_check_reload(c);
    return (void *)c;
}

void ewok_desk_disconnect(void *conn) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c) return;
    for (int i = 0; i < NSH_MAX_SURFACES; i++) {
        if (c->surfaces[i].used) {
            nsh_surface_release(&c->surfaces[i]);
        }
    }
    nsh_shadow_cache_release_all();
    nsh_frame_cache_release_all();
    nsh_gpu_close(c);
    if (c->xwin_ready || c->xwin) {
        (void)xclient_window_destroy(c->xwin);
    }
    xclient_disconnect();
    c->used = false;
    if (g_conn == c) g_conn = NULL;
    free(c);
}

int32_t ewok_desk_get_display(void *conn, uint32_t index,
                              nsh_display_info_t *out) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c || !out) return -1;
    if (index != 0) return -2;
    memset(out, 0, sizeof(*out));
    out->index = 0;
    out->width = c->width;
    out->height = c->height;
    out->scale = c->scale_x1000 ? c->scale_x1000 : g_output_scale_x1000;
    out->refresh_hz = 60;
    out->rotation = 0;
    out->shape_type = 0;
    out->shape_radius = 0;
    out->safe_x = 0;
    out->safe_y = 0;
    out->safe_w = (int32_t)c->width;
    out->safe_h = (int32_t)c->height;
    return 0;
}

int32_t ewok_desk_query_gpu(void *conn, nsh_gpu_info_t *out) {
    if (!conn || !out) return -1;
    nsh_conn_t *c = (nsh_conn_t *)conn;
    memset(out, 0, sizeof(*out));
    out->server_version = DESK_VERSION;
    out->caps_mask = 0;
    out->compositor_fps = nsh_fps_read(c);
    return 0;
}

/* ---- surfaces ------------------------------------------------------------ */

int32_t ewok_desk_surface_create(void *conn, uint32_t w, uint32_t h,
                                 uint32_t flags, nsh_surface_info_t *out) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c || !out || w == 0 || h == 0 || w > 8192 || h > 8192) return -22;
    uint32_t scale = c->scale_x1000 ? c->scale_x1000 : g_output_scale_x1000;
    uint32_t buf_w = nsh_buf_dim(w, scale);
    uint32_t buf_h = nsh_buf_dim(h, scale);
    uint32_t stride = buf_w * 4u;
    uint64_t bytes64 = (uint64_t)stride * (uint64_t)buf_h;
    if (bytes64 == 0 || bytes64 > (uint64_t)64 * 1024 * 1024) return -12;
    int slot = -1;
    for (int i = 0; i < NSH_MAX_SURFACES; i++) {
        if (!c->surfaces[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -12;
    nsh_surface_t *s = &c->surfaces[slot];
    memset(s, 0, sizeof(*s));
    if (c->gpu_comp) {
        uint32_t align = c->gpu_align ? c->gpu_align : 1U;
        uint64_t aligned_stride =
            ((uint64_t)stride + (uint64_t)align - 1ULL) &
            ~((uint64_t)align - 1ULL);
        uint64_t aligned_bytes = aligned_stride * (uint64_t)buf_h;
        uint64_t alloc_bytes = (aligned_bytes + 4095ULL) & ~4095ULL;
        if (aligned_stride <= 0xffffffffULL && alloc_bytes > 0 &&
            alloc_bytes <= NSH_GPU_DMA_MAX) {
            long va = mk_dma_alloc((unsigned long)alloc_bytes, 4096UL);
            if (va > 0) {
                long pa = mk_phys((const void *)(unsigned long)va);
                if (pa > 0 &&
                    ((uint64_t)pa & (uint64_t)(align - 1U)) == 0) {
                    memset((void *)(unsigned long)va, 0,
                           (size_t)alloc_bytes);
                    s->pixels = (uint32_t *)(unsigned long)va;
                    s->stride = (uint32_t)aligned_stride;
                    s->phys = (uint64_t)pa;
                    s->dma = true;
                    s->dma_bytes = (uint32_t)alloc_bytes;
                } else {
                    (void)mk_unmap_phys((unsigned long)va,
                                        (unsigned long)alloc_bytes);
                }
            }
        }
    }
    if (!s->pixels) {
        s->pixels = (uint32_t *)calloc(1, (size_t)bytes64);
        if (!s->pixels) return -12;
        s->stride = stride;
        s->phys = 0;
        s->dma = false;
        s->dma_bytes = 0;
    }
    s->used = true;
    s->conn = c;
    s->id = ++c->next_surface_id;
    s->w = w;
    s->h = h;
    s->buf_w = buf_w;
    s->buf_h = buf_h;
    s->flags = flags;
    s->bound_win_id = 0;
    s->pending_frame = false;
    out->handle = s;
    out->id = s->id;
    out->width = s->w;
    out->height = s->h;
    out->stride = s->stride;
    out->pixels = s->pixels;
    out->buffer_width = s->buf_w;
    out->buffer_height = s->buf_h;
    return 0;
}

int32_t ewok_desk_surface_commit(void *conn, void *surf_handle,
                                 const int32_t *rects_xywh,
                                 uint32_t rect_count) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_surface_t *s = (nsh_surface_t *)surf_handle;
    if (!c || !s || !s->used) return -1;
    s->pending_frame = true;
    s->pending_frame_id = ++c->next_frame_id;
    nsh_win_t *w = nsh_find_win(s->bound_win_id);
    if (w && w->mapped) {
        if (rect_count > 0 && rects_xywh) {
            if (rect_count > 32) rect_count = 32;
            for (uint32_t i = 0; i < rect_count; i++) {
                int32_t rx = rects_xywh[i * 4 + 0];
                int32_t ry = rects_xywh[i * 4 + 1];
                int32_t rw = rects_xywh[i * 4 + 2];
                int32_t rh = rects_xywh[i * 4 + 3];
                if (rw <= 0 || rh <= 0) continue;
                if (rx < 0) {
                    rw += rx;
                    rx = 0;
                }
                if (ry < 0) {
                    rh += ry;
                    ry = 0;
                }
                nsh_damage_add(c, w->x + rx, w->y + ry, rw, rh);
            }
        } else {
            nsh_damage_add(c, w->x, w->y, w->w, w->h);
        }
    }
    return 0;
}

int32_t ewok_desk_surface_destroy(void *conn, void *surf_handle) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_surface_t *s = (nsh_surface_t *)surf_handle;
    if (!c || !s || !s->used) return -1;
    nsh_win_t *w = nsh_find_win(s->bound_win_id);
    if (w) nsh_damage_win(c, w);
    nsh_surface_release(s);
    s->bound_win_id = 0;
    s->used = false;
    s->pending_frame = false;
    return 0;
}

/* ---- windows ------------------------------------------------------------- */

int32_t ewok_desk_win_create(void *conn, void *surf_handle, uint32_t type,
                             uint32_t flags, int32_t x, int32_t y,
                             const char *title, const char *app_id,
                             nsh_win_conf_t *out_conf) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_surface_t *s = (nsh_surface_t *)surf_handle;
    if (!c || !s || !s->used) return -1;
    if (type > DESK_WIN_TYPE_NOTIFICATION) return -22;
    nsh_win_t *bound = nsh_find_win(s->bound_win_id);
    if (bound && bound->used) return -16;
    int slot = -1;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        if (!c->wins[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return -12;
    nsh_win_t *w = &c->wins[slot];
    memset(w, 0, sizeof(*w));
    w->used = true;
    w->conn = c;
    w->id = ++c->next_win_id;
    w->surface_id = s->id;
    w->type = type;
    w->flags = nsh_eff_flags(type, flags);
    w->state = DESK_WIN_STATE_NORMAL;
    w->prev_state = DESK_WIN_STATE_NORMAL;
    w->w = (int32_t)s->w;
    w->h = (int32_t)s->h;
    w->epoch = 1;
    w->z = ++c->next_z;
    w->cursor_id = 1;
    nsh_copy_str(w->title, sizeof(w->title), title ? title : "");
    nsh_copy_str(w->app_id, sizeof(w->app_id), app_id ? app_id : "nsh");
    w->mapped = false;
    w->focused = false;
    nsh_place_new_window(c, w, x, y, w->flags);
    nsh_save_normal_geom(w);
    s->bound_win_id = w->id;
    if (out_conf) {
        memset(out_conf, 0, sizeof(*out_conf));
        out_conf->win_id = w->id;
        out_conf->surface_id = w->surface_id;
        out_conf->x = w->x;
        out_conf->y = w->y;
        out_conf->w = w->w;
        out_conf->h = w->h;
        out_conf->state = w->state;
        out_conf->flags = w->flags;
        out_conf->epoch = w->epoch;
    }
    nsh_win_info_changed(c);
    return 0;
}

int32_t ewok_desk_win_destroy(void *conn, int32_t win_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    bool had_focus = (c->focus_win_id == w->id || w->focused);
    nsh_damage_win(c, w);
    nsh_surface_t *s = nsh_find_surface(w->surface_id);
    if (s && s->bound_win_id == w->id) s->bound_win_id = 0;
    if (c->ptr_win_id == w->id) c->ptr_win_id = 0;
    if (c->grab_win_id == w->id) c->grab_win_id = 0;
    if (c->press_win_id == w->id) c->press_win_id = 0;
    if (c->drag_win_id == w->id) {
        c->drag_win_id = 0;
        c->drag_from_max = false;
    }
    if (c->resize_win_id == w->id) {
        c->resize_win_id = 0;
        c->resize_edges = 0;
    }
    if (c->last_title_win_id == w->id) c->last_title_win_id = 0;
    w->mapped = false;
    w->focused = false;
    w->used = false;
    if (had_focus) {
        if (c->focus_win_id == win_id) c->focus_win_id = 0;
        nsh_focus_next(c);
    }
    nsh_win_info_changed(c);
    return 0;
}

int32_t ewok_desk_win_show(void *conn, int32_t win_id, uint8_t show) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    bool want = show != 0;
    if (want && !w->mapped) {
        w->mapped = true;
        bool sent_configure = false;
        if (w->state == DESK_WIN_STATE_MINIMIZED) {
            w->state = w->prev_state;
            if (w->state == DESK_WIN_STATE_MAXIMIZED)
                nsh_apply_maximized_geom(c, w);
            else if (w->state == DESK_WIN_STATE_FULLSCREEN)
                nsh_apply_fullscreen_geom(c, w);
            w->epoch++;
            nsh_win_emit_state(w);
            nsh_win_send_configure(w);
            sent_configure = true;
        }
        if (w->type == DESK_WIN_TYPE_NORMAL ||
            w->type == DESK_WIN_TYPE_DIALOG) {
            nsh_win_raise(c, w);
            if (c->focus_win_id == 0 ||
                (w->flags & DESK_WIN_FLAG_TAKE_FOCUS) != 0)
                nsh_focus_set(c, w);
        }
        /* Sync the first configure (notably a size fitted by the platform)
         * with the client immediately after mapping. */
        if (!sent_configure) nsh_win_send_configure(w);
        nsh_win_info_changed(c);
        nsh_damage_win(c, w);
    } else if (!want && w->mapped) {
        nsh_damage_win(c, w);
        w->mapped = false;
        if (w->focused || c->focus_win_id == w->id) {
            w->focused = false;
            nsh_win_send_simple(w, DESK_EVT_WIN_FOCUS_OUT, 0);
            if (c->focus_win_id == w->id) c->focus_win_id = 0;
            nsh_focus_next(c);
        }
        if (c->ptr_win_id == w->id) c->ptr_win_id = 0;
        if (c->grab_win_id == w->id) c->grab_win_id = 0;
        if (c->press_win_id == w->id) c->press_win_id = 0;
        nsh_win_info_changed(c);
    }
    return 0;
}

int32_t ewok_desk_win_set_title(void *conn, int32_t win_id,
                                const char *title) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    char nt[DESK_MAX_TITLE];
    nsh_copy_str(nt, sizeof(nt), title ? title : "");
    if (strcmp(w->title, nt) != 0) {
        nsh_damage_win(c, w);
        nsh_copy_str(w->title, sizeof(w->title), nt);
        w->epoch++;
        nsh_win_send_configure(w);
        nsh_win_info_changed(c);
        nsh_damage_win(c, w);
    }
    return 0;
}

int32_t ewok_desk_win_set_flags(void *conn, int32_t win_id, uint32_t flags) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    uint32_t nf = nsh_eff_flags(w->type, flags);
    if (nf != w->flags) {
        nsh_damage_win(c, w);
        w->flags = nf;
        w->epoch++;
        nsh_win_send_configure(w);
        nsh_win_info_changed(c);
        nsh_damage_win(c, w);
    }
    return 0;
}

int32_t ewok_desk_win_set_state(void *conn, int32_t win_id, uint32_t state) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    return nsh_change_state(w, state);
}

int32_t ewok_desk_win_set_surface(void *conn, int32_t win_id,
                                  int32_t surface_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    nsh_surface_t *ns = nsh_find_surface(surface_id);
    if (!c || !w || !ns) return -1;
    if (ns->bound_win_id && ns->bound_win_id != w->id) return -16;
    nsh_surface_t *old = nsh_find_surface(w->surface_id);
    if (old && old->bound_win_id == w->id) old->bound_win_id = 0;
    ns->bound_win_id = w->id;
    w->surface_id = ns->id;
    bool dims_changed =
        (w->w != (int32_t)ns->w || w->h != (int32_t)ns->h);
    if (dims_changed) {
        nsh_damage_win(c, w);
        w->w = (int32_t)ns->w;
        w->h = (int32_t)ns->h;
        if (w->state == DESK_WIN_STATE_NORMAL) nsh_save_normal_geom(w);
        w->epoch++;
        nsh_win_send_configure(w);
        nsh_damage_win(c, w);
    }
    nsh_win_info_changed(c);
    return 0;
}

int32_t ewok_desk_win_set_geometry(void *conn, int32_t win_id, int32_t x,
                                   int32_t y, int32_t w, int32_t h) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *win = nsh_find_win(win_id);
    if (!c || !win) return -1;
    if (w < 1) w = win->w;
    if (h < 1) h = win->h;
    if (win->x != x || win->y != y || win->w != w || win->h != h) {
        nsh_damage_win(c, win);
        win->x = x;
        win->y = y;
        win->w = w;
        win->h = h;
        if (win->state == DESK_WIN_STATE_NORMAL) nsh_save_normal_geom(win);
        win->epoch++;
        nsh_win_send_configure(win);
        nsh_win_info_changed(c);
        nsh_damage_win(c, win);
    }
    return 0;
}

int32_t ewok_desk_win_set_strut(void *conn, int32_t win_id, uint32_t edge,
                                int32_t size) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    w->strut_edge = size > 0 ? edge : DESK_EDGE_NONE;
    w->strut_size = size > 0 ? size : 0;
    nsh_damage_all(c);
    return 0;
}

int32_t ewok_desk_win_raise(void *conn, int32_t win_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    nsh_win_raise(c, w);
    return 0;
}

int32_t ewok_desk_win_activate(void *conn, int32_t win_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    if (w->type != DESK_WIN_TYPE_NORMAL &&
        w->type != DESK_WIN_TYPE_DIALOG)
        return -22;
    if (w->state == DESK_WIN_STATE_MINIMIZED)
        (void)nsh_change_state(w, DESK_WIN_STATE_NORMAL);
    if (!w->mapped) {
        w->mapped = true;
        w->epoch++;
        nsh_win_send_configure(w);
        nsh_win_info_changed(c);
    }
    nsh_win_raise(c, w);
    if ((w->flags & DESK_WIN_FLAG_NO_FOCUS) == 0) nsh_focus_set(c, w);
    nsh_damage_win(c, w);
    return 0;
}

int32_t ewok_desk_win_request_focus(void *conn, int32_t win_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    if ((w->flags & DESK_WIN_FLAG_NO_FOCUS) == 0 && w->mapped)
        nsh_focus_set(c, w);
    return 0;
}

int32_t ewok_desk_win_request_close(void *conn, int32_t win_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    nsh_win_send_simple(w, DESK_EVT_WIN_CLOSE, DESK_WIN_CLOSE_WM);
    return 0;
}

int32_t ewok_desk_win_set_cursor(void *conn, int32_t win_id,
                                 uint32_t cursor_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    w->cursor_id = cursor_id;
    return 0;
}

int32_t ewok_desk_win_interactive_move(void *conn, int32_t win_id) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    if ((c->buttons & DESK_BTN_LEFT) == 0) return -22;
    c->drag_win_id = w->id;
    c->drag_dx = c->mouse_x - w->x;
    c->drag_dy = c->mouse_y - w->y;
    c->drag_from_max = (w->state == DESK_WIN_STATE_MAXIMIZED);
    nsh_win_raise(c, w);
    return 0;
}

int32_t ewok_desk_win_interactive_resize(void *conn, int32_t win_id,
                                         uint32_t edges) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w) return -1;
    if ((edges & (DESK_EDGE_TOP | DESK_EDGE_BOTTOM | DESK_EDGE_LEFT |
                  DESK_EDGE_RIGHT)) == 0)
        return -22;
    if ((c->buttons & DESK_BTN_LEFT) == 0) return -22;
    c->resize_win_id = w->id;
    c->resize_edges = edges;
    c->resize_start_x = c->mouse_x;
    c->resize_start_y = c->mouse_y;
    c->resize_orig_x = w->x;
    c->resize_orig_y = w->y;
    c->resize_orig_w = w->w;
    c->resize_orig_h = w->h;
    c->last_resize_cfg_ms = (uint64_t)oa_clock_ms();
    nsh_win_raise(c, w);
    return 0;
}

int32_t ewok_desk_pointer_grab(void *conn, int32_t win_id, uint8_t enable) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c) return -1;
    if (enable) {
        if (!nsh_find_win(win_id)) return -1;
        c->grab_win_id = win_id;
    } else if (c->grab_win_id == win_id) {
        c->grab_win_id = 0;
    }
    return 0;
}

int32_t ewok_desk_win_subscribe(void *conn, uint8_t enable, uint32_t filter) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c) return -1;
    c->subscribed = enable != 0;
    c->sub_filter = filter;
    if (c->subscribed) {
        nsh_desk_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.kind = DESK_EVT_WIN_INFO;
        ev.u0 = DESK_WIN_INFO_SNAPSHOT;
        nsh_push_event(c, &ev);
    }
    return 0;
}

static bool nsh_win_in_list_rule(const nsh_win_t *w, bool include_all) {
    if (!w || !w->used) return false;
    if (!w->mapped && w->state != DESK_WIN_STATE_MINIMIZED) return false;
    if (include_all) return true;
    if (w->type != DESK_WIN_TYPE_NORMAL &&
        w->type != DESK_WIN_TYPE_DIALOG)
        return false;
    if (w->flags & DESK_WIN_FLAG_SKIP_TASKBAR) return false;
    return true;
}

int32_t ewok_desk_win_list(void *conn, uint32_t filter, nsh_win_info_t *out,
                           uint32_t cap, uint32_t *out_total) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c || !out || cap == 0) return -1;
    nsh_win_t *cand[NSH_MAX_WINDOWS];
    int n = 0;
    bool include_all = (filter & DESK_WIN_LIST_INCLUDE_ALL) != 0;
    for (int i = 0; i < NSH_MAX_WINDOWS; i++) {
        nsh_win_t *w = &c->wins[i];
        if (nsh_win_in_list_rule(w, include_all)) cand[n++] = w;
    }
    for (int i = 1; i < n; i++) {
        nsh_win_t *key = cand[i];
        uint32_t kl = nsh_win_layer(key);
        int j = i - 1;
        while (j >= 0 && (nsh_win_layer(cand[j]) > kl ||
                          (nsh_win_layer(cand[j]) == kl &&
                           cand[j]->z > key->z))) {
            cand[j + 1] = cand[j];
            j--;
        }
        cand[j + 1] = key;
    }
    if (out_total) *out_total = (uint32_t)n;
    uint32_t got = (uint32_t)n < cap ? (uint32_t)n : cap;
    for (uint32_t i = 0; i < got; i++) {
        nsh_win_t *w = cand[i];
        memset(&out[i], 0, sizeof(out[i]));
        out[i].win_id = w->id;
        out[i].type = w->type;
        out[i].state = w->state;
        out[i].flags = w->flags;
        out[i].x = w->x;
        out[i].y = w->y;
        out[i].w = w->w;
        out[i].h = w->h;
        out[i].z = w->z;
        out[i].focused = (c->focus_win_id == w->id || w->focused) ? 1 : 0;
        out[i].mapped = w->mapped ? 1 : 0;
    }
    return (int32_t)got;
}

int32_t ewok_desk_win_get_text(void *conn, int32_t win_id, uint32_t field,
                               uint8_t *out, uint32_t cap) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    nsh_win_t *w = nsh_find_win(win_id);
    if (!c || !w || !out || cap == 0) return -1;
    const char *src = field == 0 ? w->title : w->app_id;
    uint32_t len = (uint32_t)strlen(src);
    if (len >= cap) len = cap - 1;
    memcpy(out, src, len);
    out[len] = 0;
    return (int32_t)len;
}

int32_t ewok_desk_wait_event(void *conn, nsh_desk_event_t *out,
                             int32_t timeout_ms) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c || !out) return -1;
    long start_ms = oa_clock_ms();
    for (;;) {
        nsh_pump(c);
        if (nsh_pop_event(c, out)) return 1;
        if (timeout_ms == 0) return 0;
        long now = oa_clock_ms();
        if (timeout_ms > 0 && start_ms >= 0 && now >= 0 &&
            (uint64_t)(now - start_ms) >= (uint64_t)timeout_ms)
            return 0;
        nsh_theme_check_reload_at(c, now);
        unsigned long wait_ms =
            (c->buttons || c->drag_win_id || c->resize_win_id) ? 1UL : 4UL;
        mk_sleep(wait_ms);
    }
}

int32_t ewok_desk_peek_event(void *conn, nsh_desk_event_t *out) {
    nsh_conn_t *c = (nsh_conn_t *)conn;
    if (!c || !out) return 0;
    return nsh_pop_event(c, out) ? 1 : 0;
}

/* ---- VFS listing --------------------------------------------------------- */

int32_t ewok_vfs_list(const char *path, nsh_vfs_entry_t *out, uint32_t cap) {
    if (!path || !out || cap == 0) return -1;
    oa_stat_t st;
    if (oa_stat(path, &st) < 0) return -1;
    if (st.type != 2) return -2;
    uint32_t added = 0;
    unsigned long cursor = 0;
    while (added < cap) {
        fs_dirent_t de;
        memset(&de, 0, sizeof(de));
        long rc = fs_readdir(path, cursor, &de);
        if (rc <= 0) break;
        cursor++;
        if (!de.name[0] || strcmp(de.name, ".") == 0 ||
            strcmp(de.name, "..") == 0)
            continue;
        nsh_vfs_entry_t *e = &out[added];
        memset(e, 0, sizeof(*e));
        size_t n = strlen(de.name);
        if (n >= sizeof(e->name)) n = sizeof(e->name) - 1;
        memcpy(e->name, de.name, n);
        e->name[n] = 0;
        bool is_dir = de.type == 2;
        e->kind = is_dir ? 1 : 2;
        char full[256];
        int fn = snprintf(full, sizeof(full), "%s/%s", path, de.name);
        oa_stat_t child;
        if (fn > 0 && (size_t)fn < sizeof(full) &&
            oa_stat(full, &child) >= 0) {
            if (child.type == 2) e->kind = 1;
            e->size = (int64_t)child.size;
        }
        e->mode = (e->kind == 1) ? 0040755u : 0100644u;
        added++;
    }
    return (int32_t)added;
}

/* ---- background image + process launch ----------------------------------- */

uint32_t *ewok_load_bg_scaled(const char *path, int32_t dw, int32_t dh,
                              int32_t fit_mode) {
    if (!path || !path[0] || dw <= 0 || dh <= 0) return NULL;
    return osa_nsh_load_bg_scaled(path, dw, dh, fit_mode);
}

void ewok_free_pixels(uint32_t *px) {
    if (px) osa_nsh_free_pixels(px);
}

int32_t ewok_spawn_detached(const char *const *argv, int32_t argc) {
    (void)argv;
    (void)argc;
    return -1;
}

/* ---- Subsurface control channel (in-process, no external engines) -------- */

#define EWOK_SUB_CTL_MAGIC 0x44535542u

typedef struct {
    uint32_t magic;
    uint32_t cmd_seq;
    uint32_t cmd_ack;
    uint32_t status_seq;
    char cmd_buf[512];
    char status_buf[3072];
    int32_t id;
} nsh_sub_ctl_t;

static int32_t g_sub_ctl_seq = 5000;

void *ewok_sub_ctl_create(int32_t *out_shm_id) {
    if (!out_shm_id) return NULL;
    *out_shm_id = -1;
    nsh_sub_ctl_t *ctl = (nsh_sub_ctl_t *)calloc(1, sizeof(*ctl));
    if (!ctl) return NULL;
    ctl->magic = EWOK_SUB_CTL_MAGIC;
    ctl->id = ++g_sub_ctl_seq;
    *out_shm_id = ctl->id;
    return ctl;
}

int32_t ewok_sub_ctl_send_cmd(void *ptr, const char *cmd) {
    if (!ptr || !cmd) return -1;
    nsh_sub_ctl_t *ctl = (nsh_sub_ctl_t *)ptr;
    if (ctl->magic != EWOK_SUB_CTL_MAGIC) return -1;
    size_t n = strlen(cmd);
    if (n >= sizeof(ctl->cmd_buf)) n = sizeof(ctl->cmd_buf) - 1;
    memcpy(ctl->cmd_buf, cmd, n);
    ctl->cmd_buf[n] = 0;
    ctl->cmd_seq++;
    return 0;
}

int32_t ewok_sub_ctl_read_status(void *ptr, uint8_t *out, uint32_t cap) {
    if (!ptr || !out || cap < 2) return -1;
    nsh_sub_ctl_t *ctl = (nsh_sub_ctl_t *)ptr;
    if (ctl->magic != EWOK_SUB_CTL_MAGIC) return -1;
    (void)ctl;
    return -1;
}

void ewok_sub_ctl_destroy(int32_t shm_id, void *ptr) {
    (void)shm_id;
    if (ptr) free(ptr);
}

/* ---- libdui draw-call forwarding ----------------------------------------- */

static dui_font_t *ensure_dui_font(int32_t role) {
    static bool s_fonts_ready = false;
    if (!s_fonts_ready) {
        s_fonts_ready = true;
        dui_font_init();
    }
    dui_font_role_t r = (role == 1) ? DUI_FONT_ROLE_MONO
                       : (role == 2) ? DUI_FONT_ROLE_TITLE
                                     : DUI_FONT_ROLE_UI;
    dui_font_t *f = dui_font_role(r);
    return f != NULL ? f : dui_font_role(DUI_FONT_ROLE_DEFAULT);
}

void ewok_dui_clear(uint32_t *pixels, int32_t w, int32_t h,
                    uint32_t stride_bytes, uint32_t argb) {
    if (!pixels || w <= 0 || h <= 0) return;
    gfx_t g;
    gfx_init(&g, pixels, (uint32_t)w, (uint32_t)h, stride_bytes);
    gfx_clear(&g, argb);
}

void ewok_dui_set_clip(int32_t x, int32_t y, int32_t w, int32_t h) {
    int32_t sx = nsh_scale_coord(x);
    int32_t sy = nsh_scale_coord(y);
    int32_t sw = nsh_scale_span(x, w);
    int32_t sh = nsh_scale_span(y, h);
    dui_draw_set_clip(sx, sy, sw, sh);
}

void ewok_dui_clear_clip(void) { dui_draw_clear_clip(); }

void ewok_dui_fill_rrect(uint32_t *pixels, int32_t w, int32_t h,
                         uint32_t stride_bytes, int32_t x, int32_t y,
                         int32_t rw, int32_t rh, int32_t radius,
                         uint32_t argb) {
    if (!pixels || w <= 0 || h <= 0 || rw <= 0 || rh <= 0) return;
    gfx_t g;
    gfx_init(&g, pixels, (uint32_t)w, (uint32_t)h, stride_bytes);
    int32_t sx = nsh_scale_coord(x), sy = nsh_scale_coord(y);
    int32_t sw = nsh_scale_span(x, rw), sh = nsh_scale_span(y, rh);
    int32_t sr = nsh_scale_coord(radius > 0 ? radius : 0);
    dui_draw_rrect_fill(&g, sx, sy, sw, sh, sr, argb);
}

void ewok_dui_gradient(uint32_t *pixels, int32_t w, int32_t h,
                       uint32_t stride_bytes, int32_t x, int32_t y,
                       int32_t rw, int32_t rh, int32_t radius, uint32_t c0,
                       uint32_t c1, uint8_t horizontal) {
    if (!pixels || w <= 0 || h <= 0 || rw <= 0 || rh <= 0) return;
    gfx_t g;
    gfx_init(&g, pixels, (uint32_t)w, (uint32_t)h, stride_bytes);
    int32_t sx = nsh_scale_coord(x), sy = nsh_scale_coord(y);
    int32_t sw = nsh_scale_span(x, rw), sh = nsh_scale_span(y, rh);
    int32_t sr = nsh_scale_coord(radius > 0 ? radius : 0);
    dui_draw_gradient(&g, sx, sy, sw, sh, sr, c0, c1, horizontal ? 1 : 0);
}

void ewok_dui_stroke_rrect(uint32_t *pixels, int32_t w, int32_t h,
                           uint32_t stride_bytes, int32_t x, int32_t y,
                           int32_t rw, int32_t rh, int32_t radius,
                           int32_t thickness, uint32_t argb) {
    if (!pixels || w <= 0 || h <= 0 || rw <= 0 || rh <= 0 || thickness <= 0)
        return;
    gfx_t g;
    gfx_init(&g, pixels, (uint32_t)w, (uint32_t)h, stride_bytes);
    int32_t sx = nsh_scale_coord(x), sy = nsh_scale_coord(y);
    int32_t sw = nsh_scale_span(x, rw), sh = nsh_scale_span(y, rh);
    int32_t sr = nsh_scale_coord(radius > 0 ? radius : 0);
    int32_t st = nsh_scale_coord(thickness);
    if (st < 1) st = 1;
    dui_draw_rrect_outline(&g, sx, sy, sw, sh, sr, st, argb);
}

void ewok_dui_shadow(uint32_t *pixels, int32_t w, int32_t h,
                     uint32_t stride_bytes, int32_t x, int32_t y,
                     int32_t rw, int32_t rh, int32_t radius, int32_t blur,
                     int32_t dx, int32_t dy, uint32_t argb) {
    if (!pixels || w <= 0 || h <= 0 || rw <= 0 || rh <= 0 || blur <= 0)
        return;
    gfx_t g;
    gfx_init(&g, pixels, (uint32_t)w, (uint32_t)h, stride_bytes);
    int32_t sx = nsh_scale_coord(x + dx), sy = nsh_scale_coord(y);
    int32_t sw = nsh_scale_span(x + dx, rw), sh = nsh_scale_span(y, rh);
    int32_t sr = nsh_scale_coord(radius > 0 ? radius : 0);
    int32_t sb = nsh_scale_coord(blur);
    if (sb < 1) sb = 1;
    int32_t sdy = nsh_scale_coord(y + dy) - sy;
    dui_draw_shadow(&g, sx, sy, sw, sh, sr, sb, sdy, argb);
}

void ewok_dui_draw_text(uint32_t *pixels, int32_t w, int32_t h,
                        uint32_t stride_bytes, int32_t x, int32_t y,
                        int32_t box_w, int32_t box_h, uint8_t has_box_w,
                        uint8_t has_box_h, uint32_t argb, int32_t size,
                        uint8_t bold, uint8_t align, uint8_t vcenter,
                        int32_t role, uint8_t has_clip, int32_t cx, int32_t cy,
                        int32_t cw, int32_t ch, const char *text) {
    if (!pixels || !text || !text[0] || w <= 0 || h <= 0) return;
    gfx_t g;
    gfx_init(&g, pixels, (uint32_t)w, (uint32_t)h, stride_bytes);
    dui_font_t *f = ensure_dui_font(role);
    int32_t px = nsh_scale_coord(size < 8 ? 8 : size);
    if (px < 8) px = 8;
    int32_t sx = nsh_scale_coord(x), sy = nsh_scale_coord(y);
    int32_t sw = nsh_scale_span(x, box_w);
    int32_t sh = nsh_scale_span(y, box_h);
    int32_t scx = nsh_scale_coord(cx), scy = nsh_scale_coord(cy);
    int32_t scw = nsh_scale_span(cx, cw), sch = nsh_scale_span(cy, ch);
    dui_align_t al = align == 1   ? DUI_ALIGN_CENTER
                     : align == 2 ? DUI_ALIGN_RIGHT
                                  : DUI_ALIGN_LEFT;
    if (has_box_w) {
        int32_t bh = has_box_h ? sh : dui_font_height(f, px);
        dui_text_draw_box_styled(&g, f, px, sx, sy, sw, bh, text, argb,
                                 bold != 0, al, vcenter != 0, has_clip != 0,
                                 scx, scy, scw, sch);
    } else {
        dui_text_draw_styled(&g, f, px, sx, sy, text, argb, bold != 0,
                             has_clip != 0, scx, scy, scw, sch);
    }
}

void ewok_dui_blit_argb(uint32_t *pixels, int32_t w, int32_t h,
                        uint32_t stride_bytes, const uint8_t *src_argb,
                        int32_t sw, int32_t sh, int32_t dx, int32_t dy,
                        uint8_t has_clip, int32_t cx, int32_t cy, int32_t cw,
                        int32_t ch) {
    if (!pixels || !src_argb || w <= 0 || h <= 0 || sw <= 0 || sh <= 0) return;
    int32_t stride_px = (int32_t)(stride_bytes / 4u);
    int32_t pdx = nsh_scale_coord(dx), pdy = nsh_scale_coord(dy);
    int32_t pdw = nsh_scale_span(dx, sw), pdh = nsh_scale_span(dy, sh);
    if (pdw <= 0 || pdh <= 0) return;
    int32_t pcx0 = has_clip ? nsh_scale_coord(cx) : 0;
    int32_t pcy0 = has_clip ? nsh_scale_coord(cy) : 0;
    int32_t pcx1 = has_clip ? nsh_scale_coord(cx + cw) : w;
    int32_t pcy1 = has_clip ? nsh_scale_coord(cy + ch) : h;
    if (pcx0 < 0) pcx0 = 0;
    if (pcy0 < 0) pcy0 = 0;
    if (pcx1 > w) pcx1 = w;
    if (pcy1 > h) pcy1 = h;
    int32_t px0 = nsh_max(pdx, pcx0);
    int32_t py0 = nsh_max(pdy, pcy0);
    int32_t px1 = nsh_min(pdx + pdw, pcx1);
    int32_t py1 = nsh_min(pdy + pdh, pcy1);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > w) px1 = w;
    if (py1 > h) py1 = h;
    if (px0 >= px1 || py0 >= py1) return;
    for (int32_t py = py0; py < py1; py++) {
        int32_t sy = (int32_t)(((long long)(py - pdy) * sh) / pdh);
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        uint32_t *drow = pixels + (uint32_t)py * (uint32_t)stride_px;
        const uint8_t *srow = src_argb + (size_t)sy * (size_t)sw * 4u;
        long long num = (long long)(px0 - pdx) * sw;
        int32_t sx = (int32_t)(num / pdw);
        long long acc = num % pdw;
        for (int32_t px = px0; px < px1; px++) {
            if (sx < 0) sx = 0;
            if (sx >= sw) sx = sw - 1;
            const uint8_t *s = srow + (size_t)sx * 4u;
            uint32_t sa = s[0];
            if (sa == 0u) goto next_blit_px;
            uint32_t sr = s[1], sg = s[2], sb = s[3];
            if (sa == 255u) {
                drow[px] = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
                goto next_blit_px;
            }
            uint32_t dst = drow[px];
            uint32_t da = dst >> 24;
            uint32_t inv = 255u - sa;
            uint32_t out_a = sa + da * inv / 255u;
            if (out_a == 0u) {
                drow[px] = 0u;
                goto next_blit_px;
            }
            uint32_t dw = da * inv / 255u;
            uint32_t r = (sr * sa + ((dst >> 16) & 0xFFu) * dw) / out_a;
            uint32_t gg = (sg * sa + ((dst >> 8) & 0xFFu) * dw) / out_a;
            uint32_t b = (sb * sa + (dst & 0xFFu) * dw) / out_a;
            if (r > 255u) r = 255u;
            if (gg > 255u) gg = 255u;
            if (b > 255u) b = 255u;
            if (out_a > 255u) out_a = 255u;
            drow[px] = (out_a << 24) | (r << 16) | (gg << 8) | b;
        next_blit_px:
            acc += sw;
            while (acc >= pdw) {
                acc -= pdw;
                sx++;
            }
        }
    }
}
