/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * EL0 XWin window manager / rendering service core for the microkernel.
 *
 * Ported from YiYiYa duck/modules/xwin (window tree, z-order, title-bar
 * decorations, event dispatch, cursor/compositing/theme colors and built-in
 * font).  The Duck kernel module is host-OS-specific and cannot be linked
 * unchanged into a microkernel: this EL0 service keeps the window-manager
 * design while replacing vga_device_t/thread/page/syscall dependencies with
 * display.v1 framebuffer mapping, USB HID input.v1 events and xclient IPC.
 * The process entry, endpoint registration and recv/reply loop live in
 * system/xserver.
 */

#include "runtime.h"
#include "display.h"
#include "gpu.h"
#include "libuser.h"
#include "oa_config.h"
#include "input.h"
#include "stdio.h"
#include "xclient.h"
#include "xfont.h"
#include "xserver_service.h"
#include "runtime.h"

#define XSERVER_MAX_WINDOWS 6
#define XSERVER_TITLE_H 18
#define XSERVER_BORDER 1
#define XSERVER_BUTTON_SIZE 10
#define XSERVER_BUTTON_GAP 2
#define XSERVER_BUTTON_MARGIN 4
#define XSERVER_MIN_WINDOW_W 64
#define XSERVER_MIN_WINDOW_H 64
#define XSERVER_RESIZE_CORNER 16
#define XSERVER_WINDOW_SLOT_VA 0x48800000UL
#define XSERVER_WINDOW_SLOT_SIZE 0x1000000UL
#define XSERVER_EVENT_QUEUE 32
#define XSERVER_CURSOR_SIZE 16
#define XSERVER_CURSOR_MAX_PX 64

typedef struct {
    unsigned int used;
    unsigned int id;
    unsigned int owner_uid;
    unsigned int visible;
    int x;
    int y;
    unsigned int width;
    unsigned int height;
    /* Client surface dimensions currently valid in the shared framebuffer;
     * differs from width/height while a resize is being acknowledged. */
    unsigned int surf_w;
    unsigned int surf_h;
    unsigned int buf_scale_x1000;
    unsigned int maximized;
    unsigned int minimized;
    unsigned int borderless;
    unsigned int client_decor;
    unsigned int chrome_custom;
    xclient_window_chrome_t chrome;
    int restore_x;
    int restore_y;
    unsigned int restore_w;
    unsigned int restore_h;
    unsigned int z;
    unsigned int shm_id;
    unsigned long shm_va;
    unsigned int shm_mapped;
    unsigned char *fb;
    unsigned long long fb_phys;
    char title[9];
    xclient_event_t events[XSERVER_EVENT_QUEUE];
    unsigned int ev_head;
    unsigned int ev_tail;
} xserver_window_t;

static xserver_window_t g_windows[XSERVER_MAX_WINDOWS];
static unsigned int g_next_window_id = 1;
static unsigned int g_z_counter;
static unsigned int g_focus_id;
static unsigned int g_drag_id;
static int g_drag_dx;
static int g_drag_dy;
static unsigned int g_resize_id;
static int g_resize_start_mouse_x;
static int g_resize_start_mouse_y;
static unsigned int g_resize_start_w;
static unsigned int g_resize_start_h;
static unsigned int g_press_id;
static int g_mouse_x;
static int g_mouse_y;
static long long g_mouse_rem_x;
static long long g_mouse_rem_y;
static unsigned int g_mouse_buttons;
static int g_display_ready;
static int g_display_dev = -1;
static unsigned int *g_display_fb;
static unsigned int g_display_fb_phys;
static unsigned int g_display_fb_size;
/* Logical output geometry used by window management/hit testing/input. */
static unsigned int g_display_w;
static unsigned int g_display_h;
/* Physical framebuffer geometry and output scale used for drawing. */
static unsigned int g_display_fb_w;
static unsigned int g_display_fb_h;
/* Rotated physical drawing surface size (swapped for 90/270 rotation). */
static unsigned int g_display_out_w;
static unsigned int g_display_out_h;
/* Output scale in thousandths (1000 = 1x, 2000 = 2x). */
static unsigned int g_display_scale = 1000;
/* Output rotation in degrees clockwise: 0/90/180/270.  Scene pixels in
 * [0,g_display_out_w)x[0,g_display_out_h) are rotated into the native
 * framebuffer when scanned out. */
static unsigned int g_display_rotate;
static unsigned int g_display_pitch;
static unsigned int g_display_bpp;
static int g_gpu_dev = -1;
static int g_gpu_comp;
static unsigned long long g_gpu_retry_ms;
static unsigned int g_gpu_align;
static unsigned int g_gpu_flags;
static int g_gpu_logged_present;
#define XSERVER_GPU_RETRY_MS 250ULL
static int g_dirty;
static int g_cursor_dirty;
static unsigned long g_input_active_until_ms;
/* Monotonic millisecond clock resolved from the runtime.v1 TIME iface
 * (OA_IFACE_TIME).  The EL0 process entry, kernel builds via runtime-kernel
 * / mono-posix default, all provide the same iface, so the core never
 * depends on libuser (oa_*) or a platform timer directly. */
static const oa_time_ops_t *g_time_ops;
static void *g_time_ctx;
static int g_cursor_drawn_x;
static int g_cursor_drawn_y;
static int g_cursor_drawn_w;
static int g_cursor_drawn_h;
static int g_cursor_backing_valid;
static unsigned int g_cursor_backing[XSERVER_CURSOR_MAX_PX][XSERVER_CURSOR_MAX_PX];
static int g_clip_x0;
static int g_clip_y0;
static int g_clip_x1;
static int g_clip_y1;
static int g_drag_dirty;
static unsigned int g_drag_window_id;
static int g_drag_old_x0;
static int g_drag_old_y0;
static int g_drag_old_x1;
static int g_drag_old_y1;
static int g_drag_new_x0;
static int g_drag_new_y0;
static int g_drag_new_x1;
static int g_drag_new_y1;
static unsigned int g_present_count __attribute__((unused));
static int g_display_log_present = 1;
/* Topmost FPS overlay (OSD). */
static int g_fps_show = 1;
static unsigned long g_fps_win_start_ms;
static unsigned int g_fps_frames;
static unsigned int g_fps_value;
static unsigned long g_fps_last_ms;
#define XSERVER_MAX_SCENE_DIM 4096
static int g_blit_map_x[XSERVER_MAX_SCENE_DIM];
static int g_blit_map_y[XSERVER_MAX_SCENE_DIM];
/* Tile dimensions for rotated blits: the scene-x span becomes the source
 * read length, scene-y becomes the contiguous physical-row write length.
 * 32x64 keeps the tile in L1 while letting non-cacheable framebuffer stores
 * run in 256-byte contiguous bursts. */
#define XSERVER_BLIT_TILE_W 32
#define XSERVER_BLIT_TILE_H 64
static unsigned int g_blit_tile[XSERVER_BLIT_TILE_H][XSERVER_BLIT_TILE_W];

static void log_line(const char *text) {
    oa_puts(text);
}

static __attribute__((noinline)) unsigned long long xs_perf_ns(void) {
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

static unsigned long long g_xs_pres_ns, g_xs_gpu_ns, g_xs_last_log_ns;
static unsigned int g_xs_pres_frames;

static void xs_perf_note(unsigned long long pres_ns) {
    g_xs_pres_ns += pres_ns;
    g_xs_pres_frames++;
    unsigned long long now = xs_perf_ns();
    if (g_xs_pres_frames < 20 &&
        (g_xs_last_log_ns == 0 ||
         now - g_xs_last_log_ns < 1000000000ULL)) {
        return;
    }
    char line[192];
    unsigned int f = g_xs_pres_frames;
    oa_snprintf(line, sizeof(line),
                "[xserver] perf f=%u avg=%lluus gpu=%lluus\n", f,
                (g_xs_pres_ns / f) / 1000ULL,
                (g_xs_gpu_ns / f) / 1000ULL);
    log_line(line);
    g_xs_pres_ns = 0;
    g_xs_gpu_ns = 0;
    g_xs_pres_frames = 0;
    g_xs_last_log_ns = now;
}

static unsigned int scale_dim(unsigned int logical, unsigned int scale_x1000) {
    return (unsigned int)(((unsigned long long)logical *
                           (unsigned long long)scale_x1000 + 999ULL) /
                          1000ULL);
}

/* Maps a logical coordinate/size boundary to physical pixels.  Identity at
 * scale 1000 and exact doubling at scale 2000. */
static int scale_coord(int value) {
    long long n = (long long)value * (long long)g_display_scale;
    if (n >= 0) {
        return (int)((n + 999) / 1000);
    }
    return (int)(-(((-n) + 999) / 1000));
}

static int window_buf_fits(unsigned int scale_x1000, unsigned int width,
                           unsigned int height) {
    if (width == 0 || height == 0 || scale_x1000 < 500U ||
        scale_x1000 > XCLIENT_MAX_BUFFER_SCALE) {
        return 0;
    }
    unsigned long long bw = scale_dim(width, scale_x1000);
    unsigned long long bh = scale_dim(height, scale_x1000);
    unsigned long long bytes = bw * bh * 4ULL;
    return bytes > 0 && bytes <= (unsigned long long)XCLIENT_MAX_WINDOW_BYTES;
}

static void clip_full(void) {
    g_clip_x0 = 0;
    g_clip_y0 = 0;
    g_clip_x1 = (int)g_display_w;
    g_clip_y1 = (int)g_display_h;
}

static int clip_set_rect(int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)g_display_w) x1 = (int)g_display_w;
    if (y1 > (int)g_display_h) y1 = (int)g_display_h;
    if (x0 >= x1 || y0 >= y1) {
        return 0;
    }
    g_clip_x0 = x0;
    g_clip_y0 = y0;
    g_clip_x1 = x1;
    g_clip_y1 = y1;
    return 1;
}

static xserver_window_t *window_by_id(unsigned int id) {
    if (id == 0) {
        return 0;
    }
    for (int i = 0; i < XSERVER_MAX_WINDOWS; i++) {
        if (g_windows[i].used && g_windows[i].id == id) {
            return &g_windows[i];
        }
    }
    return 0;
}

static xserver_window_t *window_alloc(void) {
    for (int i = 0; i < XSERVER_MAX_WINDOWS; i++) {
        if (!g_windows[i].used) {
            return &g_windows[i];
        }
    }
    return 0;
}

/* Fullscreen and client-decorated windows have no server title bar/border. */
static int window_frameless(const xserver_window_t *w) {
    return w && (w->borderless || w->client_decor);
}

static void window_content_coord(const xserver_window_t *w, int mx, int my,
                                 int *cx, int *cy) {
    int bx = window_frameless(w) ? 0 : XSERVER_BORDER;
    int by = window_frameless(w)
                 ? 0
                 : XSERVER_TITLE_H + XSERVER_BORDER;
    int x = mx - w->x - bx;
    int y = my - w->y - by;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (w->width > 0 && x >= (int)w->width) x = (int)w->width - 1;
    if (w->height > 0 && y >= (int)w->height) y = (int)w->height - 1;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    *cx = x;
    *cy = y;
}

static void window_bounds(const xserver_window_t *w, int x, int y,
                          int *x0, int *y0, int *x1, int *y1) {
    if (window_frameless(w)) {
        *x0 = x;
        *y0 = y;
        *x1 = x + (int)w->width;
        *y1 = y + (int)w->height;
        return;
    }
    int fw = (int)w->width + 2 * XSERVER_BORDER;
    int fh = (int)w->height + XSERVER_TITLE_H + 2 * XSERVER_BORDER;
    *x0 = x;
    *y0 = y;
    /* Include the +3/+4 offset shadow drawn to the right/bottom. */
    *x1 = x + fw + 3;
    *y1 = y + fh + 4;
}

enum {
    XSERVER_BTN_NONE = 0,
    XSERVER_BTN_MIN = 1,
    XSERVER_BTN_MAX = 2,
    XSERVER_BTN_CLOSE = 3,
};

static void window_button_layout(const xserver_window_t *w, int *min_x,
                                 int *max_x, int *close_x, int *by) {
    int title_x = w->x + XSERVER_BORDER;
    int title_w = (int)w->width;
    int right = title_x + title_w;
    int cx = right - XSERVER_BUTTON_MARGIN - XSERVER_BUTTON_SIZE;
    int y = w->y + XSERVER_BORDER +
            (XSERVER_TITLE_H - XSERVER_BUTTON_SIZE) / 2;
    *close_x = cx;
    *max_x = cx - (XSERVER_BUTTON_SIZE + XSERVER_BUTTON_GAP);
    *min_x = *max_x - (XSERVER_BUTTON_SIZE + XSERVER_BUTTON_GAP);
    *by = y;
}

static int window_button_at(const xserver_window_t *w, int mx, int my) {
    if (window_frameless(w)) {
        return XSERVER_BTN_NONE;
    }
    int min_x, max_x, close_x, by;
    window_button_layout(w, &min_x, &max_x, &close_x, &by);
    if (my < by || my >= by + XSERVER_BUTTON_SIZE) {
        return XSERVER_BTN_NONE;
    }
    if (mx >= close_x && mx < close_x + XSERVER_BUTTON_SIZE) {
        return XSERVER_BTN_CLOSE;
    }
    if (mx >= max_x && mx < max_x + XSERVER_BUTTON_SIZE) {
        return XSERVER_BTN_MAX;
    }
    if (mx >= min_x && mx < min_x + XSERVER_BUTTON_SIZE) {
        return XSERVER_BTN_MIN;
    }
    return XSERVER_BTN_NONE;
}

static xserver_window_t *window_at(int x, int y) {
    xserver_window_t *best = 0;
    for (int i = 0; i < XSERVER_MAX_WINDOWS; i++) {
        xserver_window_t *w = &g_windows[i];
        if (!w->used || !w->visible) {
            continue;
        }
        int fx = w->x;
        int fy = w->y;
        int fw = window_frameless(w)
                     ? (int)w->width
                     : (int)w->width + 2 * XSERVER_BORDER;
        int fh = window_frameless(w)
                     ? (int)w->height
                     : (int)w->height + XSERVER_TITLE_H +
                           2 * XSERVER_BORDER;
        if (x < fx || y < fy || x >= fx + fw || y >= fy + fh) {
            continue;
        }
        if (!best || w->z > best->z) {
            best = w;
        }
    }
    return best;
}

static void window_raise(xserver_window_t *w) {
    if (!w) {
        return;
    }
    w->z = ++g_z_counter;
}

static void window_push_event(xserver_window_t *w, const xclient_event_t *ev) {
    if (!w || !ev) {
        return;
    }
    unsigned int next = (w->ev_head + 1) % XSERVER_EVENT_QUEUE;
    if (next == w->ev_tail) {
        w->ev_tail = (w->ev_tail + 1) % XSERVER_EVENT_QUEUE;
    }
    w->events[w->ev_head] = *ev;
    w->events[w->ev_head].window_id = w->id;
    w->ev_head = next;
}

static int event_is_geometry(unsigned int type) {
    return type == XCLIENT_EVENT_RESIZE ||
           type == XCLIENT_EVENT_MAXIMIZE ||
           type == XCLIENT_EVENT_RESTORE ||
           type == XCLIENT_EVENT_MINIMIZE;
}

static void window_push_resize_event(xserver_window_t *w, unsigned int old_w,
                                     unsigned int old_h) {
    /* Coalesce back-to-back RESIZE events while the user drags the corner:
     * the client only needs the latest dimensions, otherwise a fast drag
     * floods the queue and delayed presents spill into the next window drag. */
    if (w->ev_head != w->ev_tail) {
        unsigned int prev =
            (w->ev_head + XSERVER_EVENT_QUEUE - 1) % XSERVER_EVENT_QUEUE;
        xclient_event_t *last = &w->events[prev];
        if (last->type == XCLIENT_EVENT_RESIZE) {
            last->width = w->width;
            last->height = w->height;
            last->window_id = w->id;
            return;
        }
    }
    xclient_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = XCLIENT_EVENT_RESIZE;
    ev.width = w->width;
    ev.height = w->height;
    ev.old_width = old_w;
    ev.old_height = old_h;
    window_push_event(w, &ev);
}

static void window_push_state_event(xserver_window_t *w, unsigned int type,
                                    unsigned int old_w, unsigned int old_h) {
    xclient_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.width = w->width;
    ev.height = w->height;
    ev.old_width = old_w;
    ev.old_height = old_h;
    window_push_event(w, &ev);
}

static void window_focus(xserver_window_t *w) {
    unsigned int new_id = w ? w->id : 0;
    if (g_focus_id == new_id) {
        if (w) {
            window_raise(w);
        }
        return;
    }
    xserver_window_t *old = window_by_id(g_focus_id);
    if (old && old != w) {
        xclient_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = XCLIENT_EVENT_FOCUS_OUT;
        window_push_event(old, &ev);
    }
    g_focus_id = w ? w->id : 0;
    if (w) {
        xclient_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = XCLIENT_EVENT_FOCUS_IN;
        window_push_event(w, &ev);
        window_raise(w);
    }
    g_dirty = 1;
}

static void window_clamp_size(const xserver_window_t *w, int nw, int nh,
                              int min_w, int min_h, int *out_w, int *out_h) {
    if (nw < 1) {
        nw = 1;
    }
    if (nh < 1) {
        nh = 1;
    }
    if (min_w < 1) {
        min_w = 1;
    }
    if (min_h < 1) {
        min_h = 1;
    }
    if (g_display_ready) {
        int max_w = (int)g_display_w - 2 * XSERVER_BORDER - w->x;
        int max_h = (int)g_display_h - XSERVER_TITLE_H -
                    2 * XSERVER_BORDER - w->y;
        if (max_w < 1) {
            max_w = 1;
        }
        if (max_h < 1) {
            max_h = 1;
        }
        if (min_w > max_w) {
            min_w = max_w;
        }
        if (min_h > max_h) {
            min_h = max_h;
        }
        if (nw < min_w) {
            nw = min_w;
        }
        if (nh < min_h) {
            nh = min_h;
        }
        if (nw > max_w) {
            nw = max_w;
        }
        if (nh > max_h) {
            nh = max_h;
        }
    } else {
        if (nw < min_w) {
            nw = min_w;
        }
        if (nh < min_h) {
            nh = min_h;
        }
    }
    if (!window_buf_fits(w->buf_scale_x1000, (unsigned int)nw,
                         (unsigned int)nh)) {
        unsigned int scale = w->buf_scale_x1000
                                 ? w->buf_scale_x1000
                                 : XCLIENT_SCALE_ONE;
        unsigned long long max_buf_pixels =
            (unsigned long long)(XCLIENT_MAX_WINDOW_BYTES / 4UL);
        unsigned long long max_logical =
            (max_buf_pixels * 1000000ULL) /
            ((unsigned long long)scale * (unsigned long long)scale);
        if (max_logical == 0) {
            max_logical = 1;
        }
        if ((unsigned long long)nw * (unsigned long long)nh > max_logical) {
            nh = (int)(max_logical / (unsigned long long)nw);
            if (nh < 1) {
                nh = 1;
                nw = (int)max_logical;
                if (nw < 1) {
                    nw = 1;
                }
            }
        }
        while (nh > 1 &&
               !window_buf_fits(scale, (unsigned int)nw, (unsigned int)nh)) {
            nh--;
        }
        while (nw > 1 &&
               !window_buf_fits(scale, (unsigned int)nw, (unsigned int)nh)) {
            nw--;
        }
    }
    *out_w = nw;
    *out_h = nh;
}

static int window_resize_now(xserver_window_t *w, int nw, int nh,
                             int min_w, int min_h) {
    int cw = 1;
    int ch = 1;
    window_clamp_size(w, nw, nh, min_w, min_h, &cw, &ch);
    if ((unsigned int)cw == w->width && (unsigned int)ch == w->height) {
        return 0;
    }
    unsigned int old_w = w->width;
    unsigned int old_h = w->height;
    w->width = (unsigned int)cw;
    w->height = (unsigned int)ch;
    w->maximized = 0;
    window_push_resize_event(w, old_w, old_h);
    return 1;
}

static void window_minimize(xserver_window_t *w) {
    if (!w) {
        return;
    }
    w->minimized = 1;
    w->visible = 0;
    if (g_drag_id == w->id) {
        g_drag_id = 0;
    }
    if (g_resize_id == w->id) {
        g_resize_id = 0;
    }
    if (g_press_id == w->id) {
        g_press_id = 0;
    }
    if (g_focus_id == w->id) {
        window_focus(0);
    }
    window_push_state_event(w, XCLIENT_EVENT_MINIMIZE, w->width, w->height);
    g_dirty = 1;
}

static void window_toggle_maximize(xserver_window_t *w) {
    if (!w || !g_display_ready) {
        return;
    }
    unsigned int old_w = w->width;
    unsigned int old_h = w->height;
    if (w->maximized) {
        w->maximized = 0;
        w->x = w->restore_x;
        w->y = w->restore_y;
        w->width = w->restore_w;
        w->height = w->restore_h;
        if (w->x < 0) {
            w->x = 0;
        }
        if (w->y < 0) {
            w->y = 0;
        }
        if (w->width < 1) {
            w->width = 1;
        }
        if (w->height < 1) {
            w->height = 1;
        }
        if (w->width != old_w || w->height != old_h) {
            window_push_resize_event(w, old_w, old_h);
        }
        window_push_state_event(w, XCLIENT_EVENT_RESTORE, old_w, old_h);
    } else {
        w->restore_x = w->x;
        w->restore_y = w->y;
        w->restore_w = w->width;
        w->restore_h = w->height;
        w->maximized = 1;
        w->minimized = 0;
        w->visible = 1;
        w->x = 0;
        w->y = 0;
        int nw = (int)g_display_w - 2 * XSERVER_BORDER;
        int nh = (int)g_display_h - XSERVER_TITLE_H - 2 * XSERVER_BORDER;
        if (nw < 1) {
            nw = 1;
        }
        if (nh < 1) {
            nh = 1;
        }
        w->width = (unsigned int)nw;
        w->height = (unsigned int)nh;
        if (w->width != old_w || w->height != old_h) {
            window_push_resize_event(w, old_w, old_h);
        }
        window_push_state_event(w, XCLIENT_EVENT_MAXIMIZE, old_w, old_h);
    }
    if (!w->visible) {
        w->visible = 1;
        w->minimized = 0;
    }
    window_raise(w);
    g_dirty = 1;
}

static void window_restore(xserver_window_t *w) {
    if (!w) {
        return;
    }
    if (w->minimized) {
        w->minimized = 0;
        w->visible = 1;
        window_raise(w);
        window_focus(w);
        window_push_state_event(w, XCLIENT_EVENT_RESTORE, w->width, w->height);
        g_dirty = 1;
        return;
    }
    if (w->maximized) {
        unsigned int old_w = w->width;
        unsigned int old_h = w->height;
        w->maximized = 0;
        w->x = w->restore_x;
        w->y = w->restore_y;
        w->width = w->restore_w;
        w->height = w->restore_h;
        if (w->x < 0) {
            w->x = 0;
        }
        if (w->y < 0) {
            w->y = 0;
        }
        if (w->width < 1) {
            w->width = 1;
        }
        if (w->height < 1) {
            w->height = 1;
        }
        if (w->width != old_w || w->height != old_h) {
            window_push_resize_event(w, old_w, old_h);
        }
        window_push_state_event(w, XCLIENT_EVENT_RESTORE, old_w, old_h);
        window_raise(w);
        g_dirty = 1;
    }
}

/* Reads the logical display geometry and HiDPI scale from the profile's
 * display0 config (compiled into oa_instance_config.c).  scale is a plain
 * multiplier (1 = 1000, 2 = 2000); scale_x1000 overrides it when present. */
static void load_display_profile_config(unsigned int *width,
                                        unsigned int *height,
                                        unsigned int *scale_x1000) {
    int w = oa_instance_config_get_int("display0", "width", 0);
    int h = oa_instance_config_get_int("display0", "height", 0);
    *width = w >= 16 && w <= 4096 ? (unsigned int)w : 0U;
    *height = h >= 16 && h <= 4096 ? (unsigned int)h : 0U;
    int sx = oa_instance_config_get_int("display0", "scale_x1000", 0);
    if (sx >= 500 && sx <= XCLIENT_MAX_BUFFER_SCALE) {
        *scale_x1000 = (unsigned int)sx;
        return;
    }
    int scale = oa_instance_config_get_int("display0", "scale", 0);
    if (scale > 0 && scale * 1000 <= XCLIENT_MAX_BUFFER_SCALE) {
        *scale_x1000 = (unsigned int)(scale * 1000);
    } else {
        *scale_x1000 = XCLIENT_SCALE_ONE;
    }
}

static int load_display_rotation(void) {
    int rot = oa_instance_config_get_int("display0", "rotate", -1000000);
    if (rot == -1000000) {
        rot = oa_instance_config_get_int("display0", "rotation", 0);
    }
    rot %= 360;
    if (rot < 0) {
        rot += 360;
    }
    if (rot == 0 || rot == 90 || rot == 180 || rot == 270) {
        return rot;
    }
    char warn[96];
    oa_snprintf(warn, sizeof(warn),
                "[xserver] unsupported rotate=%d, using 0\n", rot);
    oa_puts(warn);
    return 0;
}

static unsigned int scene_width(const display_info_t *info, int rotate) {
    return (rotate == 90 || rotate == 270) ? info->height : info->width;
}

static unsigned int scene_height(const display_info_t *info, int rotate) {
    return (rotate == 90 || rotate == 270) ? info->width : info->height;
}

static void display_setup(void) {
    g_display_ready = 0;
    g_display_scale = XCLIENT_SCALE_ONE;
    int log_present = oa_instance_config_get_int(
        "xserver", "config.log_present", -1);
    if (log_present < 0) {
        log_present = oa_instance_config_get_int("xserver", "log_present", 1);
    }
    g_display_log_present = log_present ? 1 : 0;
    int show_fps = oa_instance_config_get_int(
        "xserver", "config.show_fps", -1);
    if (show_fps < 0) {
        show_fps = oa_instance_config_get_int("xserver", "show_fps", 1);
    }
    g_fps_show = show_fps ? 1 : 0;
    g_display_rotate = 0;
    g_display_out_w = 0;
    g_display_out_h = 0;
    unsigned int cfg_w = 0;
    unsigned int cfg_h = 0;
    unsigned int cfg_scale = XCLIENT_SCALE_ONE;
    load_display_profile_config(&cfg_w, &cfg_h, &cfg_scale);
    if (cfg_scale == 0) {
        cfg_scale = XCLIENT_SCALE_ONE;
    }
    int rotate = load_display_rotation();
    int dev = display_open(0);
    if (dev < 0) {
        log_line("[xserver] display open failed\n");
        return;
    }
    g_display_dev = dev;
    display_info_t info;
    memset(&info, 0, sizeof(info));
    if (display_info(dev, &info) != 0 || info.width == 0 ||
        info.height == 0) {
        log_line("[xserver] display info failed\n");
        return;
    }
    unsigned int logical_w = cfg_w ? cfg_w : info.width;
    unsigned int logical_h = cfg_h ? cfg_h : info.height;
    if (logical_w < 16U || logical_h < 16U) {
        logical_w = info.width;
        logical_h = info.height;
    }
    if (rotate == 90 || rotate == 270) {
        unsigned int tmp = logical_w;
        logical_w = logical_h;
        logical_h = tmp;
    }
    unsigned int scale = cfg_scale;
    unsigned int phys_w = scale_dim(logical_w, scale);
    unsigned int phys_h = scale_dim(logical_h, scale);
    if (scale < 500U || scale > XCLIENT_MAX_BUFFER_SCALE || phys_w < 16U ||
        phys_h < 16U || phys_w > 4096U || phys_h > 4096U) {
        scale = XCLIENT_SCALE_ONE;
        phys_w = logical_w;
        phys_h = logical_h;
    }
    unsigned int scene_w = scene_width(&info, rotate);
    unsigned int scene_h = scene_height(&info, rotate);
    int mode_ok =
        (phys_w == scene_w && phys_h == scene_h && info.bpp == 32U);
    if (!mode_ok) {
        unsigned int native_w =
            (rotate == 90 || rotate == 270) ? phys_h : phys_w;
        unsigned int native_h =
            (rotate == 90 || rotate == 270) ? phys_w : phys_h;
        if (display_set_mode(dev, native_w, native_h, 32U) != 0) {
            mode_ok = 0;
        } else {
            memset(&info, 0, sizeof(info));
            if (display_info(dev, &info) != 0 || info.width == 0 ||
                info.height == 0) {
                log_line("[xserver] display info failed\n");
                return;
            }
            scene_w = scene_width(&info, rotate);
            scene_h = scene_height(&info, rotate);
            mode_ok =
                (phys_w == scene_w && phys_h == scene_h && info.bpp == 32U);
        }
    }
    if (!mode_ok) {
        char warn[192];
        oa_snprintf(warn, sizeof(warn),
                    "[xserver] display mode %ux%u scale=%u rotate=%d failed, fallback 1x\n",
                    phys_w, phys_h, scale, rotate);
        oa_puts(warn);
        scale = XCLIENT_SCALE_ONE;
        phys_w = logical_w;
        phys_h = logical_h;
        scene_w = scene_width(&info, rotate);
        scene_h = scene_height(&info, rotate);
        if (phys_w != scene_w || phys_h != scene_h ||
            info.bpp != 32U) {
            unsigned int native_w =
                (rotate == 90 || rotate == 270) ? phys_h : phys_w;
            unsigned int native_h =
                (rotate == 90 || rotate == 270) ? phys_w : phys_h;
            if (display_set_mode(dev, native_w, native_h, 32U) == 0) {
                memset(&info, 0, sizeof(info));
                if (display_info(dev, &info) != 0 || info.width == 0 ||
                    info.height == 0) {
                    log_line("[xserver] display info failed\n");
                    return;
                }
                scene_w = scene_width(&info, rotate);
                scene_h = scene_height(&info, rotate);
            }
        }
        if (phys_w != scene_w || phys_h != scene_h || info.bpp != 32U) {
            logical_w = scene_w;
            logical_h = scene_h;
            phys_w = scene_w;
            phys_h = scene_h;
            scale = XCLIENT_SCALE_ONE;
        }
    }
    unsigned long map_size = 0;
    void *fb = display_map(dev, &map_size);
    if (!fb || info.width == 0 || info.height == 0 || info.pitch == 0 ||
        info.bpp != 32U) {
        log_line("[xserver] display map failed\n");
        return;
    }
    g_display_fb = (unsigned int *)fb;
    g_display_fb_phys = info.fb_phys;
    g_display_fb_size = info.fb_size;
    g_display_fb_w = info.width;
    g_display_fb_h = info.height;
    g_display_w = logical_w;
    g_display_h = logical_h;
    g_display_scale = scale;
    g_display_rotate = (unsigned int)rotate;
    g_display_out_w = scene_w;
    g_display_out_h = scene_h;
    g_display_pitch = info.pitch;
    g_display_bpp = info.bpp;
    clip_full();
    g_display_ready = 1;
    char line[160];
    oa_snprintf(line, sizeof(line),
                "[xserver] display phys=%ux%u logical=%ux%u scale=%u bpp=%u rotate=%u\n",
                (int)info.width, (int)info.height, (int)logical_w,
                (int)logical_h, (int)scale, (int)info.bpp,
                (int)g_display_rotate);
    oa_puts(line);
}

static unsigned long display_stride_px(void) {
    return (unsigned long)(g_display_pitch / 4UL);
}

/* Maps an axis-aligned rectangle in scene pixel space (post-scale,
 * pre-rotation) to the physical framebuffer.  Rotation never changes a
 * rectangle into a non-rectangle, so solid fills stay scanline-contiguous. */
static void scene_rect_to_fb(int sx0, int sy0, int sx1, int sy1,
                             int *fx0, int *fy0, int *fx1, int *fy1) {
    switch (g_display_rotate) {
        case 90:
            *fx0 = (int)g_display_fb_w - sy1;
            *fx1 = (int)g_display_fb_w - sy0;
            *fy0 = sx0;
            *fy1 = sx1;
            break;
        case 180:
            *fx0 = (int)g_display_fb_w - sx1;
            *fx1 = (int)g_display_fb_w - sx0;
            *fy0 = (int)g_display_fb_h - sy1;
            *fy1 = (int)g_display_fb_h - sy0;
            break;
        case 270:
            *fx0 = sy0;
            *fx1 = sy1;
            *fy0 = (int)g_display_fb_h - sx1;
            *fy1 = (int)g_display_fb_h - sx0;
            break;
        default:
            *fx0 = sx0;
            *fx1 = sx1;
            *fy0 = sy0;
            *fy1 = sy1;
            break;
    }
}

static void scene_pixel_to_fb(int sx, int sy, int *fx, int *fy) {
    switch (g_display_rotate) {
        case 90:
            *fx = (int)g_display_fb_w - 1 - sy;
            *fy = sx;
            break;
        case 180:
            *fx = (int)g_display_fb_w - 1 - sx;
            *fy = (int)g_display_fb_h - 1 - sy;
            break;
        case 270:
            *fx = sy;
            *fy = (int)g_display_fb_h - 1 - sx;
            break;
        default:
            *fx = sx;
            *fy = sy;
            break;
    }
}

static void fb_pixel_to_scene(int fx, int fy, int *sx, int *sy) {
    switch (g_display_rotate) {
        case 90:
            *sx = fy;
            *sy = (int)g_display_fb_w - 1 - fx;
            break;
        case 180:
            *sx = (int)g_display_fb_w - 1 - fx;
            *sy = (int)g_display_fb_h - 1 - fy;
            break;
        case 270:
            *sx = (int)g_display_fb_h - 1 - fy;
            *sy = fx;
            break;
        default:
            *sx = fx;
            *sy = fy;
            break;
    }
}

static int xserver_gpu_init(void) {
    if (g_gpu_comp) {
        return 1;
    }
    unsigned long long now_ms = xs_perf_ns() / 1000000ULL;
    if (g_gpu_retry_ms != 0 && now_ms < g_gpu_retry_ms) {
        return 0;
    }
    g_gpu_retry_ms = 0;
    g_gpu_dev = -1;
    int dev = gpu_open("gpu0");
    if (dev < 0) {
        g_gpu_retry_ms = now_ms + XSERVER_GPU_RETRY_MS;
        return 0;
    }
    gpu_comp_caps_t caps;
    memset(&caps, 0, sizeof(caps));
    if (gpu_comp_caps(dev, &caps) != 0 ||
        (caps.formats & (1U << GPU_FMT_ARGB8888)) == 0 ||
        (caps.flags & (GPU_COMP_COPY | GPU_COMP_ROTATE | GPU_COMP_SYNC)) !=
            (GPU_COMP_COPY | GPU_COMP_ROTATE | GPU_COMP_SYNC) ||
        caps.align == 0 || (caps.align & (caps.align - 1U)) != 0) {
        (void)gpu_close(dev);
        g_gpu_retry_ms = now_ms + XSERVER_GPU_RETRY_MS;
        return 0;
    }
    g_gpu_dev = dev;
    g_gpu_align = caps.align;
    g_gpu_flags = caps.flags;
    g_gpu_comp = 1;
    char line[160];
    oa_snprintf(line, sizeof(line),
                "[xserver] gpu present ready align=%u flags=0x%x\n",
                caps.align, caps.flags);
    log_line(line);
    return 1;
}

static void xserver_gpu_fail(const char *op, int rc) {
    if (g_gpu_comp) {
        char line[128];
        oa_snprintf(line, sizeof(line),
                    "[xserver] gpu present %s failed rc=%d; using cpu\n",
                    op ? op : "op", rc);
        log_line(line);
    }
    g_gpu_comp = 0;
    if (g_gpu_dev >= 0) {
        (void)gpu_close(g_gpu_dev);
        g_gpu_dev = -1;
    }
    g_gpu_logged_present = 0;
    g_gpu_retry_ms = xs_perf_ns() / 1000000ULL + XSERVER_GPU_RETRY_MS;
}

/* Direct GPU presentation for a contiguous, opaque client framebuffer.
 * Handles the clipped physical scene rectangle and the display rotation. */
static int xserver_gpu_blit_region(const xserver_window_t *w, int sw, int sh,
                                   int pdx0, int pdy0, int pdw, int pdh,
                                   int px0, int py0, int px1, int py1,
                                   int blend) {
    if (!w || !w->fb || w->fb_phys == 0 || blend) {
        return 0;
    }
    if (sw != pdw || sh != pdh) {
        return 0;
    }
    if (!xserver_gpu_init()) {
        return 0;
    }
    unsigned int align = g_gpu_align ? g_gpu_align : 1U;
    if (g_display_fb_phys == 0 || g_display_fb_w == 0 ||
        g_display_fb_h == 0 || g_display_pitch == 0 ||
        (g_display_fb_phys & (align - 1U)) != 0 ||
        (g_display_pitch & (align - 1U)) != 0 ||
        (uint64_t)g_display_fb_w * 4ULL > (uint64_t)g_display_pitch ||
        g_display_fb_w > GPU_COMP_MAX_DIM ||
        g_display_fb_h > GPU_COMP_MAX_DIM ||
        (w->fb_phys & (uint64_t)(align - 1U)) != 0 ||
        w->surf_w > GPU_COMP_MAX_DIM || w->surf_h > GPU_COMP_MAX_DIM) {
        return 0;
    }
    int rw = px1 - px0;
    int rh = py1 - py0;
    int sx = px0 - pdx0;
    int sy = py0 - pdy0;
    if (rw <= 0 || rh <= 0 || sx < 0 || sy < 0 ||
        sx + rw > sw || sy + rh > sh) {
        return 0;
    }
    int fx0 = 0, fy0 = 0, fx1 = 0, fy1 = 0;
    scene_rect_to_fb(px0, py0, px1, py1, &fx0, &fy0, &fx1, &fy1);
    if (fx0 < 0 || fy0 < 0 || fx0 >= fx1 || fy0 >= fy1 ||
        fx1 > (int)g_display_fb_w || fy1 > (int)g_display_fb_h) {
        return 0;
    }
    gpu_surface_t src;
    memset(&src, 0, sizeof(src));
    src.phys = w->fb_phys;
    src.width = (unsigned int)sw;
    src.height = (unsigned int)sh;
    src.stride = (unsigned int)sw * 4U;
    src.format = GPU_FMT_ARGB8888;
    gpu_surface_t dst;
    memset(&dst, 0, sizeof(dst));
    dst.phys = (unsigned long long)g_display_fb_phys;
    dst.width = g_display_fb_w;
    dst.height = g_display_fb_h;
    dst.stride = g_display_pitch;
    dst.format = GPU_FMT_ARGB8888;
    gpu_rect_t sr;
    sr.x = (unsigned int)sx;
    sr.y = (unsigned int)sy;
    sr.width = (unsigned int)rw;
    sr.height = (unsigned int)rh;
    gpu_rect_t dr;
    dr.x = (unsigned int)fx0;
    dr.y = (unsigned int)fy0;
    dr.width = (unsigned int)(fx1 - fx0);
    dr.height = (unsigned int)(fy1 - fy0);
    unsigned int flags = 0;
    if (g_display_rotate == 90) {
        flags = GPU_BLIT_ROT90;
    } else if (g_display_rotate == 180) {
        flags = GPU_BLIT_ROT180;
    } else if (g_display_rotate == 270) {
        flags = GPU_BLIT_ROT270;
    }
    unsigned long long _gt0 = xs_perf_ns();
    int rc = gpu_comp_blit(g_gpu_dev, &src, &sr, &dst, &dr, flags);
    if (rc == 0 && (g_gpu_flags & GPU_COMP_SYNC)) {
        rc = gpu_comp_sync(g_gpu_dev);
    }
    g_xs_gpu_ns += xs_perf_ns() - _gt0;
    if (rc != 0) {
        xserver_gpu_fail("blit", rc);
        return 0;
    }
    if (!g_gpu_logged_present) {
        g_gpu_logged_present = 1;
        char line[160];
        oa_snprintf(line, sizeof(line),
                    "[xserver] gpu present blit active rot=%u %dx%d->%dx%d\n",
                    g_display_rotate, rw, rh, fx1 - fx0, fy1 - fy0);
        log_line(line);
    }
    return 1;
}

static void fill_rect(int x, int y, int w, int h, unsigned int color) {
    if (!g_display_ready || w <= 0 || h <= 0) {
        return;
    }
    int x0 = x;
    int y0 = y;
    int x1 = x + w;
    int y1 = y + h;
    if (x0 < g_clip_x0) x0 = g_clip_x0;
    if (y0 < g_clip_y0) y0 = g_clip_y0;
    if (x1 > g_clip_x1) x1 = g_clip_x1;
    if (y1 > g_clip_y1) y1 = g_clip_y1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)g_display_w) x1 = (int)g_display_w;
    if (y1 > (int)g_display_h) y1 = (int)g_display_h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    int px0 = scale_coord(x0);
    int py0 = scale_coord(y0);
    int px1 = scale_coord(x1);
    int py1 = scale_coord(y1);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (int)g_display_out_w) px1 = (int)g_display_out_w;
    if (py1 > (int)g_display_out_h) py1 = (int)g_display_out_h;
    if (px0 >= px1 || py0 >= py1) {
        return;
    }
    int fx0, fy0, fx1, fy1;
    scene_rect_to_fb(px0, py0, px1, py1, &fx0, &fy0, &fx1, &fy1);
    unsigned long stride = display_stride_px();
    for (int fy = fy0; fy < fy1; fy++) {
        unsigned int *row = g_display_fb + (unsigned long)fy * stride;
        for (int fx = fx0; fx < fx1; fx++) {
            row[fx] = color;
        }
    }
}

static void draw_text(int x, int y, const char *text, unsigned int color) {
    if (!g_display_ready || !text) {
        return;
    }
    while (*text) {
        const u8 *glyph = xfont_get_glyph(*text++, 8);
        if (glyph) {
            for (int row = 0; row < 8; row++) {
                u8 bits = glyph[row];
                for (int col = 0; col < 8; col++) {
                    if ((bits & (0x80U >> col)) != 0) {
                        fill_rect(x + col, y + row, 1, 1, color);
                    }
                }
            }
        }
        x += 8;
        if (x > (int)g_display_w - 8) {
            break;
        }
    }
}

static inline void blit_put_pixel(unsigned int *dst, unsigned int src,
                                  int blend) {
    if (!blend) {
        *dst = src;
        return;
    }
    unsigned int a = src >> 24;
    if (a == 0) {
        return;
    }
    if (a == 255) {
        *dst = src;
        return;
    }
    unsigned int d = *dst;
    unsigned int inv = 255U - a;
    unsigned int r = (((src >> 16) & 0xFFU) * a +
                      ((d >> 16) & 0xFFU) * inv) / 255U;
    unsigned int g = (((src >> 8) & 0xFFU) * a +
                      ((d >> 8) & 0xFFU) * inv) / 255U;
    unsigned int b = ((src & 0xFFU) * a + (d & 0xFFU) * inv) / 255U;
    *dst = 0xff000000U | (r << 16) | (g << 8) | b;
}

static void blit_window(xserver_window_t *w, int dx, int dy) {
    if (!g_display_ready || !w->fb) {
        return;
    }
    int dw = (int)w->width;
    int dh = (int)w->height;
    int sw = (int)(w->surf_w ? w->surf_w : w->width);
    int sh = (int)(w->surf_h ? w->surf_h : w->height);
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) {
        return;
    }
    if ((unsigned long)sw * (unsigned long)sh * 4UL >
        XCLIENT_MAX_WINDOW_BYTES) {
        sw = dw;
        sh = dh;
    }
    int lx0 = dx;
    int ly0 = dy;
    int lx1 = dx + dw;
    int ly1 = dy + dh;
    if (lx0 < g_clip_x0) lx0 = g_clip_x0;
    if (ly0 < g_clip_y0) ly0 = g_clip_y0;
    if (lx1 > g_clip_x1) lx1 = g_clip_x1;
    if (ly1 > g_clip_y1) ly1 = g_clip_y1;
    if (lx0 >= lx1 || ly0 >= ly1) {
        return;
    }
    int pdx0 = scale_coord(dx);
    int pdy0 = scale_coord(dy);
    int pdx1 = scale_coord(dx + dw);
    int pdy1 = scale_coord(dy + dh);
    int pdw = pdx1 - pdx0;
    int pdh = pdy1 - pdy0;
    if (pdw <= 0 || pdh <= 0) {
        return;
    }
    int px0 = scale_coord(lx0);
    int py0 = scale_coord(ly0);
    int px1 = scale_coord(lx1);
    int py1 = scale_coord(ly1);
    if (px0 < pdx0) px0 = pdx0;
    if (py0 < pdy0) py0 = pdy0;
    if (px1 > pdx1) px1 = pdx1;
    if (py1 > pdy1) py1 = pdy1;
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (int)g_display_out_w) px1 = (int)g_display_out_w;
    if (py1 > (int)g_display_out_h) py1 = (int)g_display_out_h;
    if (px0 >= px1 || py0 >= py1) {
        return;
    }
    const int dst_stride_px = (int)(g_display_pitch / 4UL);
    const unsigned int *src_base = (const unsigned int *)w->fb;
    int blend = w->client_decor ? 1 : 0;
    int rect_w = px1 - px0;
    int rect_h = py1 - py0;
    if (rect_w <= 0 || rect_h <= 0 || rect_w > XSERVER_MAX_SCENE_DIM ||
        rect_h > XSERVER_MAX_SCENE_DIM) {
        return;
    }
    if (xserver_gpu_blit_region(w, sw, sh, pdx0, pdy0, pdw, pdh, px0, py0,
                                px1, py1, blend)) {
        return;
    }
    if (g_display_rotate == 0) {
        if (sw == pdw && sh == pdh) {
            for (int py = py0; py < py1; py++) {
                int sy = (int)(((unsigned long long)(py - pdy0) *
                                (unsigned long long)sh) /
                               (unsigned long long)pdh);
                if (sy < 0) sy = 0;
                if (sy >= sh) sy = sh - 1;
                const unsigned int *src =
                    src_base + (unsigned long)sy * (unsigned long)sw;
                unsigned int *dst =
                    g_display_fb +
                    (unsigned long)py * (unsigned long)dst_stride_px;
                if (px0 == pdx0 && px1 == pdx1) {
                    if (blend) {
                        for (int i = 0; i < pdw; i++) {
                            blit_put_pixel(&dst[pdx0 + i], src[i], 1);
                        }
                    } else {
                        for (int i = 0; i < pdw; i++) {
                            dst[pdx0 + i] = src[i];
                        }
                    }
                } else {
                    for (int px = px0; px < px1; px++) {
                        blit_put_pixel(&dst[px], src[px - pdx0], blend);
                    }
                }
            }
            return;
        }
        for (int py = py0; py < py1; py++) {
            int sy = (int)(((unsigned long long)(py - pdy0) *
                            (unsigned long long)sh) /
                           (unsigned long long)pdh);
            if (sy < 0) sy = 0;
            if (sy >= sh) sy = sh - 1;
            const unsigned int *src =
                src_base + (unsigned long)sy * (unsigned long)sw;
            unsigned int *dst =
                g_display_fb +
                (unsigned long)py * (unsigned long)dst_stride_px;
            unsigned long long num =
                (unsigned long long)(px0 - pdx0) * (unsigned long long)sw;
            int sx = (int)(num / (unsigned long long)pdw);
            unsigned long long acc = num % (unsigned long long)pdw;
            for (int px = px0; px < px1; px++) {
                if (sx < 0) sx = 0;
                if (sx >= sw) sx = sw - 1;
                blit_put_pixel(&dst[px], src[sx], blend);
                acc += (unsigned long long)sw;
                while (acc >= (unsigned long long)pdw) {
                    acc -= (unsigned long long)pdw;
                    sx++;
                }
            }
        }
        return;
    }
    int no_scale = (sw == pdw && sh == pdh);
    if (!no_scale) {
        for (int i = 0; i < rect_w; i++) {
            int sx = px0 + i;
            int src_x = (int)(((unsigned long long)(sx - pdx0) *
                               (unsigned long long)sw) /
                              (unsigned long long)pdw);
            if (src_x < 0) src_x = 0;
            if (src_x >= sw) src_x = sw - 1;
            g_blit_map_x[i] = src_x;
        }
        for (int j = 0; j < rect_h; j++) {
            int sy = py0 + j;
            int src_y = (int)(((unsigned long long)(sy - pdy0) *
                               (unsigned long long)sh) /
                              (unsigned long long)pdh);
            if (src_y < 0) src_y = 0;
            if (src_y >= sh) src_y = sh - 1;
            g_blit_map_y[j] = src_y;
        }
    }
    /* Tiled rotated blit: read contiguous source runs into a small tile,
     * then write contiguous framebuffer runs.  Avoids a strided cache miss
     * (and per-pixel rotation dispatch) for every pixel on 90/270 output. */
    for (int ty = py0; ty < py1; ty += XSERVER_BLIT_TILE_H) {
        int th = py1 - ty;
        if (th > XSERVER_BLIT_TILE_H) th = XSERVER_BLIT_TILE_H;
        for (int tx = px0; tx < px1; tx += XSERVER_BLIT_TILE_W) {
            int tw = px1 - tx;
            if (tw > XSERVER_BLIT_TILE_W) tw = XSERVER_BLIT_TILE_W;
            if (no_scale) {
                int src_x0 = tx - pdx0;
                for (int j = 0; j < th; j++) {
                    int src_y = ty + j - pdy0;
                    const unsigned int *srow =
                        src_base + (unsigned long)src_y *
                                       (unsigned long)sw + src_x0;
                    for (int i = 0; i < tw; i++) {
                        g_blit_tile[j][i] = srow[i];
                    }
                }
            } else {
                for (int j = 0; j < th; j++) {
                    int src_y = g_blit_map_y[(ty + j) - py0];
                    const unsigned int *srow =
                        src_base + (unsigned long)src_y *
                                       (unsigned long)sw;
                    for (int i = 0; i < tw; i++) {
                        g_blit_tile[j][i] =
                            srow[g_blit_map_x[(tx + i) - px0]];
                    }
                }
            }
            if (g_display_rotate == 90) {
                /* scene (sx, sy) -> fb (fb_w - 1 - sy, sx) */
                int fx_start = (int)g_display_fb_w - (ty + th);
                for (int i = 0; i < tw; i++) {
                    unsigned int *dst =
                        g_display_fb +
                        (unsigned long)(tx + i) *
                            (unsigned long)dst_stride_px;
                    for (int jj = 0; jj < th; jj++) {
                        blit_put_pixel(&dst[fx_start + jj],
                                       g_blit_tile[th - 1 - jj][i], blend);
                    }
                }
            } else if (g_display_rotate == 270) {
                /* scene (sx, sy) -> fb (sy, fb_h - 1 - sx) */
                for (int i = 0; i < tw; i++) {
                    unsigned int *dst =
                        g_display_fb +
                        (unsigned long)((int)g_display_fb_h - 1 - (tx + i)) *
                            (unsigned long)dst_stride_px;
                    for (int j = 0; j < th; j++) {
                        blit_put_pixel(&dst[ty + j], g_blit_tile[j][i],
                                       blend);
                    }
                }
            } else {
                /* 180: scene (sx, sy) -> fb (fb_w - 1 - sx, fb_h - 1 - sy) */
                int fx_start = (int)g_display_fb_w - (ty + th);
                for (int i = 0; i < tw; i++) {
                    unsigned int *dst =
                        g_display_fb +
                        (unsigned long)((int)g_display_fb_h - 1 - (tx + i)) *
                            (unsigned long)dst_stride_px;
                    int ii = tw - 1 - i;
                    for (int jj = 0; jj < th; jj++) {
                        blit_put_pixel(&dst[fx_start + jj],
                                       g_blit_tile[th - 1 - jj][ii], blend);
                    }
                }
            }
        }
    }
}
static void cursor_flush_phys_rect(int x, int y, int w, int h) {
    if (!g_display_ready || g_display_dev < 0) {
        return;
    }
    int x0 = x;
    int y0 = y;
    int x1 = x + w;
    int y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)g_display_out_w) x1 = (int)g_display_out_w;
    if (y1 > (int)g_display_out_h) y1 = (int)g_display_out_h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    int fx0, fy0, fx1, fy1;
    scene_rect_to_fb(x0, y0, x1, y1, &fx0, &fy0, &fx1, &fy1);
    if (display_flush_rect(g_display_dev, (unsigned int)fx0,
                           (unsigned int)fy0, (unsigned int)(fx1 - fx0),
                           (unsigned int)(fy1 - fy0)) != 0) {
        (void)display_flush(g_display_dev);
    }
}

static void flush_logical_rect(int lx0, int ly0, int lx1, int ly1) {
    int px0 = scale_coord(lx0);
    int py0 = scale_coord(ly0);
    int px1 = scale_coord(lx1);
    int py1 = scale_coord(ly1);
    cursor_flush_phys_rect(px0, py0, px1 - px0, py1 - py0);
}

static void cursor_box_phys(int lx, int ly, int *px, int *py, int *pw,
                            int *ph) {
    int x0 = scale_coord(lx);
    int y0 = scale_coord(ly);
    int x1 = scale_coord(lx + XSERVER_CURSOR_SIZE);
    int y1 = scale_coord(ly + XSERVER_CURSOR_SIZE);
    int w = x1 - x0;
    int h = y1 - y0;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (w > XSERVER_CURSOR_MAX_PX) w = XSERVER_CURSOR_MAX_PX;
    if (h > XSERVER_CURSOR_MAX_PX) h = XSERVER_CURSOR_MAX_PX;
    *px = x0;
    *py = y0;
    *pw = w;
    *ph = h;
}

static void cursor_flush_logical(int lx, int ly) {
    int px, py, pw, ph;
    cursor_box_phys(lx, ly, &px, &py, &pw, &ph);
    cursor_flush_phys_rect(px, py, pw, ph);
}

static void cursor_restore(void) {
    if (!g_display_ready || !g_cursor_backing_valid || !g_display_fb) {
        g_cursor_backing_valid = 0;
        return;
    }
    unsigned long stride = display_stride_px();
    for (int y = 0; y < g_cursor_drawn_h; y++) {
        int sy = scale_coord(g_cursor_drawn_y) + y;
        if (sy < 0 || sy >= (int)g_display_out_h) {
            continue;
        }
        for (int x = 0; x < g_cursor_drawn_w; x++) {
            int sx = scale_coord(g_cursor_drawn_x) + x;
            if (sx < 0 || sx >= (int)g_display_out_w) {
                continue;
            }
            int fx, fy;
            scene_pixel_to_fb(sx, sy, &fx, &fy);
            g_display_fb[(unsigned long)fy * stride + (unsigned long)fx] =
                g_cursor_backing[y][x];
        }
    }
    g_cursor_backing_valid = 0;
}

static void draw_cursor(void) {
    /* 16x16 left-pointer cursor matching YiYiYa Wayland's
     * eggs/weston/compat/backend-fbdev.c fbdev_cursor_arrow:
     * '#' = white outline, '.' = black interior, ' ' = transparent. */
    static const char cursor_arrow[16][17] = {
        "#               ",
        "##              ",
        "#.#             ",
        "#..#            ",
        "#...#           ",
        "#....#          ",
        "#.....#         ",
        "#......#        ",
        "#.......#       ",
        "#........#      ",
        "#.....#####     ",
        "#..#..#         ",
        "#.# #..#        ",
        "##   #..#       ",
        "#     #..#      ",
        "       ##       ",
    };
    if (!g_display_ready || !g_display_fb) {
        return;
    }
    int px, py, pw, ph;
    cursor_box_phys(g_mouse_x, g_mouse_y, &px, &py, &pw, &ph);
    /* Snapshot the physical pixels underneath the cursor so a cursor-only
     * update can restore the old position without recompositing. */
    unsigned long stride = display_stride_px();
    for (int y = 0; y < ph; y++) {
        int sy = py + y;
        for (int x = 0; x < pw; x++) {
            int sx = px + x;
            if (sx >= 0 && sx < (int)g_display_out_w && sy >= 0 &&
                sy < (int)g_display_out_h) {
                int fx, fy;
                scene_pixel_to_fb(sx, sy, &fx, &fy);
                g_cursor_backing[y][x] =
                    g_display_fb[(unsigned long)fy * stride +
                                 (unsigned long)fx];
            } else {
                g_cursor_backing[y][x] = 0;
            }
        }
    }
    g_cursor_drawn_x = g_mouse_x;
    g_cursor_drawn_y = g_mouse_y;
    g_cursor_drawn_w = pw;
    g_cursor_drawn_h = ph;
    g_cursor_backing_valid = 1;
    for (int y = 0; y < XSERVER_CURSOR_SIZE; y++) {
        for (int x = 0; x < XSERVER_CURSOR_SIZE; x++) {
            char c = cursor_arrow[y][x];
            if (c == ' ') {
                continue;
            }
            unsigned int color = (c == '#') ? 0xFFFFFFFFU : 0xFF000000U;
            fill_rect(g_mouse_x + x, g_mouse_y + y, 1, 1, color);
        }
    }
}

static void update_cursor_only(void) {
    if (!g_display_ready || !g_display_fb) {
        return;
    }
    int old_x = g_cursor_drawn_x;
    int old_y = g_cursor_drawn_y;
    int had_old = g_cursor_backing_valid;
    cursor_restore();
    draw_cursor();
    if (had_old) {
        cursor_flush_logical(old_x, old_y);
    }
    cursor_flush_logical(g_cursor_drawn_x, g_cursor_drawn_y);
}

static void draw_window(xserver_window_t *w, int focused) {
    if (window_frameless(w)) {
        blit_window(w, w->x, w->y);
        return;
    }
    int fx = w->x;
    int fy = w->y;
    int fw = (int)w->width + 2 * XSERVER_BORDER;
    int fh = (int)w->height + XSERVER_TITLE_H + 2 * XSERVER_BORDER;
    unsigned int shadow;
    unsigned int border;
    unsigned int title_top;
    unsigned int title_bottom;
    unsigned int text_color;
    unsigned int min_color;
    unsigned int max_color;
    unsigned int close_color;
    unsigned int glyph;
    if (w->chrome_custom) {
        const xclient_window_chrome_t *c = &w->chrome;
        shadow = c->shadow;
        border = focused ? c->border_focus : c->border_idle;
        title_top = focused ? c->title_top_focus : c->title_top_idle;
        title_bottom =
            focused ? c->title_bottom_focus : c->title_bottom_idle;
        text_color = focused ? c->text_focus : c->text_idle;
        min_color = focused ? c->button_min : c->button_idle;
        max_color = focused ? c->button_max : c->button_idle;
        close_color = focused ? c->button_close : c->button_idle;
        glyph = c->glyph;
    } else {
        shadow = 0xff05080dU;
        border = focused ? 0xff4a7bd0U : 0xff263244U;
        title_top = focused ? 0xff2d568fU : 0xff1e2938U;
        title_bottom = focused ? 0xff1d355cU : 0xff151d29U;
        text_color = focused ? 0xfff3f7ffU : 0xffaeb9ccU;
        min_color = focused ? 0xffb08a2eU : 0xff4a5568U;
        max_color = focused ? 0xff2f855aU : 0xff4a5568U;
        close_color = focused ? 0xffb84a4aU : 0xff4a5568U;
        glyph = 0xffffffffU;
    }
    /* shadow */
    fill_rect(fx + 3, fy + 4, fw, fh, shadow);
    fill_rect(fx, fy, fw, fh, border);
    for (int row = 0; row < XSERVER_TITLE_H; row++) {
        unsigned int c = row < XSERVER_TITLE_H / 2 ? title_top : title_bottom;
        fill_rect(fx + XSERVER_BORDER, fy + XSERVER_BORDER + row,
                  (int)w->width, 1, c);
    }
    draw_text(fx + 6, fy + 5, w->title, text_color);

    int min_x, max_x, close_x, by;
    window_button_layout(w, &min_x, &max_x, &close_x, &by);
    int bs = XSERVER_BUTTON_SIZE;
    /* minimize */
    fill_rect(min_x, by, bs, bs, min_color);
    fill_rect(min_x + 2, by + 5, 6, 2, glyph);
    /* maximize / restore */
    fill_rect(max_x, by, bs, bs, max_color);
    if (!w->maximized) {
        fill_rect(max_x + 2, by + 2, 6, 1, glyph);
        fill_rect(max_x + 2, by + 7, 6, 1, glyph);
        fill_rect(max_x + 2, by + 2, 1, 6, glyph);
        fill_rect(max_x + 7, by + 2, 1, 6, glyph);
    } else {
        fill_rect(max_x + 1, by + 2, 5, 1, glyph);
        fill_rect(max_x + 1, by + 2, 1, 5, glyph);
        fill_rect(max_x + 5, by + 2, 1, 4, glyph);
        fill_rect(max_x + 1, by + 6, 5, 1, glyph);
        fill_rect(max_x + 4, by + 4, 5, 1, glyph);
        fill_rect(max_x + 4, by + 4, 1, 5, glyph);
        fill_rect(max_x + 8, by + 4, 1, 5, glyph);
        fill_rect(max_x + 4, by + 8, 5, 1, glyph);
    }
    /* close */
    fill_rect(close_x, by, bs, bs, close_color);
    for (int i = 0; i < 6; i++) {
        fill_rect(close_x + 2 + i, by + 2 + i, 1, 1, glyph);
        fill_rect(close_x + 7 - i, by + 2 + i, 1, 1, glyph);
    }
    blit_window(w, fx + XSERVER_BORDER,
                fy + XSERVER_TITLE_H + XSERVER_BORDER);
}

static unsigned int screen_checksum(void) {
    if (!g_display_ready || !g_display_fb) {
        return 0;
    }
    unsigned int hash = 2166136261U;
    unsigned long stride_px = g_display_pitch / 4UL;
    for (unsigned int y = 0; y < g_display_fb_h; y++) {
        const unsigned int *row =
            g_display_fb + (unsigned long)y * stride_px;
        for (unsigned int x = 0; x < g_display_fb_w; x++) {
            unsigned int v = row[x];
            hash ^= v & 0xFFU;
            hash *= 16777619U;
            hash ^= (v >> 8) & 0xFFU;
            hash *= 16777619U;
            hash ^= (v >> 16) & 0xFFU;
            hash *= 16777619U;
        }
    }
    return hash;
}

static void draw_desktop(void) {
    int y0 = g_clip_y0 < 0 ? 0 : g_clip_y0;
    int y1 = g_clip_y1 > (int)g_display_h ? (int)g_display_h : g_clip_y1;
    for (int y = y0; y < y1; y++) {
        unsigned int t = (unsigned int)y * 255U /
                         (g_display_h ? g_display_h : 1U);
        unsigned int r = 18U + (6U * (255U - t)) / 255U;
        unsigned int g = 28U + (10U * (255U - t)) / 255U;
        unsigned int b = 48U + (18U * (255U - t)) / 255U;
        fill_rect(0, y, (int)g_display_w, 1,
                  0xff000000U | (r << 16) | (g << 8) | b);
    }
}

static void draw_windows(void) {
    /* composite visible windows in ascending z order */
    for (int order = 0; order < XSERVER_MAX_WINDOWS; order++) {
        xserver_window_t *next = 0;
        for (int i = 0; i < XSERVER_MAX_WINDOWS; i++) {
            xserver_window_t *w = &g_windows[i];
            if (!w->used || !w->visible || w->z == 0 ||
                (w->z & 0x80000000U) != 0) {
                continue;
            }
            if (!next || w->z < next->z) {
                next = w;
            }
        }
        if (!next) {
            break;
        }
        next->z |= 0x80000000U; /* temporary visited bit */
        draw_window(next, next->id == g_focus_id);
    }
    for (int i = 0; i < XSERVER_MAX_WINDOWS; i++) {
        g_windows[i].z &= ~0x80000000U;
    }
}

static void composite_region(int x0, int y0, int x1, int y1) {
    if (!g_display_ready || !clip_set_rect(x0, y0, x1, y1)) {
        return;
    }
    draw_desktop();
    draw_windows();
    clip_full();
}

static void composite_region_hole(int ox0, int oy0, int ox1, int oy1,
                                  int hx0, int hy0, int hx1, int hy1) {
    if (ox0 < 0) ox0 = 0;
    if (oy0 < 0) oy0 = 0;
    if (ox1 > (int)g_display_w) ox1 = (int)g_display_w;
    if (oy1 > (int)g_display_h) oy1 = (int)g_display_h;
    if (ox0 >= ox1 || oy0 >= oy1) {
        return;
    }
    int ix0 = hx0 > ox0 ? hx0 : ox0;
    int iy0 = hy0 > oy0 ? hy0 : oy0;
    int ix1 = hx1 < ox1 ? hx1 : ox1;
    int iy1 = hy1 < oy1 ? hy1 : oy1;
    if (ix0 >= ix1 || iy0 >= iy1) {
        composite_region(ox0, oy0, ox1, oy1);
        return;
    }
    composite_region(ox0, oy0, ox1, iy0);
    composite_region(ox0, iy1, ox1, oy1);
    composite_region(ox0, iy0, ix0, iy1);
    composite_region(ix1, iy0, ox1, iy1);
}

static void draw_window_overlay(xserver_window_t *w) {
    if (!w) {
        return;
    }
    int x0, y0, x1, y1;
    window_bounds(w, w->x, w->y, &x0, &y0, &x1, &y1);
    if (!clip_set_rect(x0, y0, x1, y1)) {
        clip_full();
        return;
    }
    draw_window(w, w->id == g_focus_id);
    clip_full();
}

static void draw_window_region(xserver_window_t *w, int x0, int y0, int x1,
                               int y1) {
    if (!w) {
        return;
    }
    if (!clip_set_rect(x0, y0, x1, y1)) {
        clip_full();
        return;
    }
    draw_window(w, w->id == g_focus_id);
    clip_full();
}

static void drag_reset(void) {
    g_drag_dirty = 0;
    g_drag_window_id = 0;
    g_drag_old_x0 = 0;
    g_drag_old_y0 = 0;
    g_drag_old_x1 = 0;
    g_drag_old_y1 = 0;
    g_drag_new_x0 = 0;
    g_drag_new_y0 = 0;
    g_drag_new_x1 = 0;
    g_drag_new_y1 = 0;
}

static void drag_begin_window(const xserver_window_t *w, int x, int y) {
    g_drag_window_id = w->id;
    window_bounds(w, x, y, &g_drag_old_x0, &g_drag_old_y0,
                  &g_drag_old_x1, &g_drag_old_y1);
    window_bounds(w, x, y, &g_drag_new_x0, &g_drag_new_y0,
                  &g_drag_new_x1, &g_drag_new_y1);
}

static void drag_update_window(const xserver_window_t *w, int x, int y) {
    window_bounds(w, x, y, &g_drag_new_x0, &g_drag_new_y0,
                  &g_drag_new_x1, &g_drag_new_y1);
}

static void log_present_checksum(unsigned int present_id) {
    if (!g_display_log_present) {
        g_present_count++;
        return;
    }
    unsigned int sum = screen_checksum();
    char line[128];
    oa_snprintf(line, sizeof(line),
                "[xserver] present id=%d checksum=%x\n",
                (int)present_id, (unsigned int)sum);
    oa_puts(line);
    g_present_count++;
}

static void xserver_time_resolve(void) {
    g_time_ops = 0;
    g_time_ctx = 0;
    oa_runtime_t *rt = runtime_default();
    if (!rt || !rt->ops || !rt->ops->get_iface) {
        return;
    }
    oa_iface_t iface;
    if (rt->ops->get_iface(rt, OA_IFACE_TIME, 0, &iface) == OA_OK) {
        g_time_ops = (const oa_time_ops_t *)iface.ops;
        g_time_ctx = iface.ctx;
    }
}

static unsigned long xserver_now_ms(void) {
    if (g_time_ops && g_time_ops->now_ns) {
        return (unsigned long)(g_time_ops->now_ns(g_time_ctx) / 1000000ULL);
    }
    return 0UL;
}

/* 1-second sliding-window FPS counter for the topmost overlay. */
static void fps_note_frame(void) {
    unsigned long now_ms = xserver_now_ms();
    if (g_fps_win_start_ms == 0) {
        g_fps_win_start_ms = now_ms;
        g_fps_frames = 1;
        g_fps_last_ms = now_ms;
        return;
    }
    unsigned long elapsed = now_ms - g_fps_win_start_ms;
    if (elapsed == 0) {
        elapsed = 1;
    }
    g_fps_frames++;
    if (elapsed >= 1000UL) {
        g_fps_value = (unsigned int)((unsigned long long)g_fps_frames *
                                     1000ULL / (unsigned long long)elapsed);
        g_fps_win_start_ms = now_ms;
        g_fps_frames = 1;
    }
    g_fps_last_ms = now_ms;
}

/* Draw the topmost FPS overlay in the top-left corner of the scene.  Painted
 * as the very last element of every composited frame so it always sits above
 * windows and the cursor. */
static void fps_draw_osd(void) {
    if (!g_fps_show || !g_display_ready || !g_display_fb) {
        return;
    }
    unsigned long now_ms = xserver_now_ms();
    unsigned int fps = g_fps_value;
    if (g_fps_last_ms != 0 && now_ms - g_fps_last_ms > 1500UL) {
        fps = 0; /* no recent frames */
    }
    char line[24];
    int n = snprintf(line, sizeof(line), "FPS:%u", (unsigned int)fps);
    if (n < 0) {
        n = 0;
    }
    if (n > (int)sizeof(line) - 1) {
        n = (int)sizeof(line) - 1;
    }
    line[n] = '\0';
    int text_w = n * 8;
    int bx = 6;
    int by = 6;
    int bw = text_w + 12;
    int bh = 18;
    int saved_cx0 = g_clip_x0;
    int saved_cy0 = g_clip_y0;
    int saved_cx1 = g_clip_x1;
    int saved_cy1 = g_clip_y1;
    clip_full();
    fill_rect(bx, by, bw, bh, 0xff10141aU);
    draw_text(bx + 6, by + 5, line, 0xff60ff78U);
    flush_logical_rect(bx, by, bx + bw, by + bh);
    g_clip_x0 = saved_cx0;
    g_clip_y0 = saved_cy0;
    g_clip_x1 = saved_cx1;
    g_clip_y1 = saved_cy1;
}

static void render_frame(int present, unsigned int present_id) {
    if (!g_display_ready) {
        return;
    }
    clip_full();
    draw_desktop();
    draw_windows();
    g_cursor_backing_valid = 0;
    draw_cursor();
    fps_note_frame();
    fps_draw_osd();
    if (g_display_dev >= 0) {
        (void)display_flush(g_display_dev);
    }
    if (present) {
        log_present_checksum(present_id);
    }
}

/* Client surface update (PRESENT): if the scene is otherwise clean, refresh
 * only this window's region instead of clearing/recompositing the whole
 * screen.  This keeps delayed client presents from flashing during a move
 * or resize drag. */
static void render_window_present(xserver_window_t *w, int partial, int dx,
                                  int dy, int dw, int dh, int count_fps) {
    if (!g_display_ready || !w) {
        return;
    }
    if (!w->visible) {
        log_present_checksum(w->id);
        return;
    }
    int x0, y0, x1, y1;
    int bx0, by0, bx1, by1;
    window_bounds(w, w->x, w->y, &bx0, &by0, &bx1, &by1);
    int use_partial = 0;
    if (partial && dw > 0 && dh > 0) {
        if (dx < 0) {
            dw += dx;
            dx = 0;
        }
        if (dy < 0) {
            dh += dy;
            dy = 0;
        }
        if (dx + dw > (int)w->width) dw = (int)w->width - dx;
        if (dy + dh > (int)w->height) dh = (int)w->height - dy;
        if (dw > 0 && dh > 0 &&
            !(dx == 0 && dy == 0 && dw == (int)w->width &&
              dh == (int)w->height)) {
            int ox = window_frameless(w) ? 0 : XSERVER_BORDER;
            int oy = window_frameless(w)
                         ? 0
                         : XSERVER_TITLE_H + XSERVER_BORDER;
            x0 = w->x + ox + dx;
            y0 = w->y + oy + dy;
            x1 = x0 + dw;
            y1 = y0 + dh;
            if (x0 < bx0) x0 = bx0;
            if (y0 < by0) y0 = by0;
            if (x1 > bx1) x1 = bx1;
            if (y1 > by1) y1 = by1;
            if (x0 < x1 && y0 < y1) {
                use_partial = 1;
            }
        }
    }
    if (!use_partial) {
        x0 = bx0;
        y0 = by0;
        x1 = bx1;
        y1 = by1;
    }
    int old_cx = g_cursor_drawn_x;
    int old_cy = g_cursor_drawn_y;
    int had_old = g_cursor_backing_valid;
    cursor_restore();
    int topmost = 1;
    for (int i = 0; i < XSERVER_MAX_WINDOWS; i++) {
        xserver_window_t *o = &g_windows[i];
        if (!o->used || !o->visible || o == w) {
            continue;
        }
        if (o->z > w->z) {
            topmost = 0;
            break;
        }
    }
    if (topmost) {
        /* Direct overlay never clears the window interior: no flicker on the
         * single-buffered framebuffer. */
        if (use_partial) {
            draw_window_region(w, x0, y0, x1, y1);
        } else {
            draw_window_overlay(w);
        }
    } else {
        composite_region(x0, y0, x1, y1);
    }
    clip_full();
    g_cursor_backing_valid = 0;
    draw_cursor();
    flush_logical_rect(x0, y0, x1, y1);
    if (had_old) {
        cursor_flush_logical(old_cx, old_cy);
    }
    cursor_flush_logical(g_cursor_drawn_x, g_cursor_drawn_y);
    if (count_fps) {
        fps_note_frame();
    }
    fps_draw_osd();
    log_present_checksum(w->id);
}

static void handle_create(oa_ipc_msg_t *msg) {
    xserver_window_t *w = window_alloc();
    if (!w) {
        msg->code = -12;
        return;
    }
    unsigned int width = (unsigned int)msg->words[2];
    unsigned int height = (unsigned int)msg->words[3];
    unsigned int scale_x1000 = (unsigned int)msg->words[6];
    if (scale_x1000 == 0) {
        scale_x1000 = XCLIENT_SCALE_ONE;
    }
    if (width == 0 || height == 0 ||
        !window_buf_fits(scale_x1000, width, height)) {
        msg->code = -22;
        return;
    }
    if (msg->cap == 0) {
        msg->code = -22;
        return;
    }
    unsigned int kind = 0, object = 0, rights = 0;
    if (rt_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != OA_CAP_OBJ_SHM) {
        msg->code = -22;
        return;
    }
    int slot = (int)(w - g_windows);
    unsigned long va = XSERVER_WINDOW_SLOT_VA +
                       (unsigned long)slot * XSERVER_WINDOW_SLOT_SIZE;
    if (rt_shm_map((long)object, va, OA_SHM_READ | OA_SHM_WRITE) != 0) {
        msg->code = -12;
        return;
    }
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->id = g_next_window_id++;
    w->owner_uid = msg->uid;
    w->visible = 1;
    w->x = (int)(long)msg->words[0];
    w->y = (int)(long)msg->words[1];
    if (g_display_ready) {
        if (w->x < 0) w->x = 0;
        if (w->y < 0) w->y = 0;
        if (w->x > (int)g_display_w - 40) w->x = (int)g_display_w - 40;
        if (w->y > (int)g_display_h - XSERVER_TITLE_H) {
            w->y = (int)g_display_h - XSERVER_TITLE_H;
        }
    }
    w->width = width;
    w->height = height;
    w->buf_scale_x1000 = scale_x1000;
    w->surf_w = scale_dim(width, scale_x1000);
    w->surf_h = scale_dim(height, scale_x1000);
    w->z = ++g_z_counter;
    w->shm_id = object;
    w->shm_va = va;
    w->shm_mapped = 1;
    w->fb = (unsigned char *)va;
    long fb_pa = rt_shm_phys((long)object);
    w->fb_phys = fb_pa > 0 ? (unsigned long long)(unsigned long)fb_pa : 0ULL;
    unsigned long t0 = msg->words[4];
    unsigned long t1 = msg->words[5];
    int tlen = 0;
    for (int i = 0; i < 4; i++) {
        char c = (char)((t0 >> (8 * i)) & 0xFFU);
        if (c) w->title[tlen++] = c;
    }
    for (int i = 0; i < 4; i++) {
        char c = (char)((t1 >> (8 * i)) & 0xFFU);
        if (c) w->title[tlen++] = c;
    }
    w->title[tlen] = 0;
    if (tlen == 0) {
        w->title[0] = 'Y';
        w->title[1] = 'U';
        w->title[2] = 'I';
        w->title[3] = 0;
    }
    window_raise(w);
    window_focus(w);
    msg->code = 0;
    msg->words[0] = w->id;
    char line[128];
    oa_snprintf(line, sizeof(line),
                "[xserver] window create id=%d %dx%d title=%s\n",
                (int)w->id, (int)width, (int)height, w->title);
    oa_puts(line);
    g_dirty = 1;
}

static void handle_destroy(oa_ipc_msg_t *msg) {
    unsigned int id = (unsigned int)msg->words[0];
    xserver_window_t *w = window_by_id(id);
    if (!w) {
        msg->code = -22;
        return;
    }
    if (w->shm_mapped) {
        (void)rt_shm_unmap((long)w->shm_id, w->shm_va);
    }
    if (g_focus_id == id) {
        g_focus_id = 0;
    }
    if (g_drag_id == id) {
        g_drag_id = 0;
    }
    if (g_resize_id == id) {
        g_resize_id = 0;
    }
    if (g_press_id == id) {
        g_press_id = 0;
    }
    memset(w, 0, sizeof(*w));
    g_dirty = 1;
    msg->code = 0;
}

static unsigned int chrome_lo(unsigned long v) {
    return (unsigned int)(v & 0xFFFFFFFFUL);
}

static unsigned int chrome_hi(unsigned long v) {
    return (unsigned int)((v >> 32) & 0xFFFFFFFFUL);
}

static void xserver_pack_event_words(const xclient_event_t *ev,
                                     unsigned long *w) {
    w[0] = ev->type;
    if (ev->type == XCLIENT_EVENT_MOUSE_MOVE ||
        ev->type == XCLIENT_EVENT_MOUSE_DOWN ||
        ev->type == XCLIENT_EVENT_MOUSE_UP ||
        ev->type == XCLIENT_EVENT_MOUSE_WHEEL) {
        w[1] = (unsigned long)(long)ev->x;
        w[2] = (unsigned long)(long)ev->y;
        w[3] = ev->button;
        w[4] = (unsigned long)(long)ev->wheel;
    } else if (event_is_geometry(ev->type)) {
        w[1] = ev->width;
        w[2] = ev->height;
        w[3] = ev->old_width;
        w[4] = ev->old_height;
    } else {
        w[1] = ev->keycode;
        w[2] = ev->pressed;
        w[3] = ev->mods;
        w[4] = ev->ch;
    }
}

static int window_op_authorized(const oa_ipc_msg_t *msg) {
    switch ((unsigned int)msg->label) {
    case XCLIENT_OP_DESTROY:
    case XCLIENT_OP_PRESENT:
    case XCLIENT_OP_MOVE:
    case XCLIENT_OP_SHOW:
    case XCLIENT_OP_TITLE:
    case XCLIENT_OP_GET_EVENT:
    case XCLIENT_OP_GET_EVENTS:
    case XCLIENT_OP_RESIZE:
    case XCLIENT_OP_MINIMIZE:
    case XCLIENT_OP_MAXIMIZE:
    case XCLIENT_OP_RESTORE:
    case XCLIENT_OP_FULLSCREEN:
    case XCLIENT_OP_CHROME:
    case XCLIENT_OP_DECOR:
        break;
    default:
        return 1;
    }
    xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
    if (!w) {
        return 1; /* let the switch report -22 */
    }
    return msg->uid == 0 || w->owner_uid == msg->uid;
}

static void handle_message(oa_ipc_msg_t *msg) {
    msg->code = 0;
    if (!window_op_authorized(msg)) {
        msg->code = -1;
        return;
    }
    switch ((unsigned int)msg->label) {
        case XCLIENT_OP_CREATE:
            handle_create(msg);
            break;
        case XCLIENT_OP_DISPLAY_INFO: {
            msg->code = 0;
            msg->words[0] = g_display_w;
            msg->words[1] = g_display_h;
            msg->words[2] = g_display_fb_w;
            msg->words[3] = g_display_fb_h;
            msg->words[4] = g_display_scale;
            msg->words[5] = g_display_fb_phys;
            msg->words[6] = g_display_fb_size;
            msg->words[7] = g_display_pitch;
            msg->words[8] = g_display_bpp;
            break;
        }
        case XCLIENT_OP_CHROME: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            xclient_window_chrome_t *c = &w->chrome;
            c->title_top_focus = chrome_lo(msg->words[1]);
            c->title_bottom_focus = chrome_hi(msg->words[1]);
            c->title_top_idle = chrome_lo(msg->words[2]);
            c->title_bottom_idle = chrome_hi(msg->words[2]);
            c->border_focus = chrome_lo(msg->words[3]);
            c->border_idle = chrome_hi(msg->words[3]);
            c->text_focus = chrome_lo(msg->words[4]);
            c->text_idle = chrome_hi(msg->words[4]);
            c->button_min = chrome_lo(msg->words[5]);
            c->button_max = chrome_hi(msg->words[5]);
            c->button_close = chrome_lo(msg->words[6]);
            c->button_idle = chrome_hi(msg->words[6]);
            c->glyph = chrome_lo(msg->words[7]);
            c->shadow = chrome_hi(msg->words[7]);
            w->chrome_custom = 1;
            g_dirty = 1;
            break;
        }
        case XCLIENT_OP_DECOR: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            w->client_decor = msg->words[1] ? 1U : 0U;
            g_dirty = 1;
            break;
        }
        case XCLIENT_OP_DESTROY:
            handle_destroy(msg);
            break;
        case XCLIENT_OP_PRESENT: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            unsigned int sw = (unsigned int)msg->words[3];
            unsigned int sh = (unsigned int)msg->words[4];
            unsigned int stride = (unsigned int)msg->words[5];
            unsigned int scale_x1000 = (unsigned int)msg->words[6];
            if (sw == 0 || sh == 0) {
                /* Compatibility with older xclient protocol: words 1/2. */
                sw = (unsigned int)msg->words[1];
                sh = (unsigned int)msg->words[2];
                stride = sw * 4U;
            }
            if (sw > 0 && sh > 0 &&
                (stride == 0 || stride == sw * 4U) &&
                (unsigned long)sw * (unsigned long)sh * 4UL <=
                    XCLIENT_MAX_WINDOW_BYTES) {
                w->surf_w = sw;
                w->surf_h = sh;
                if (scale_x1000 >= 500U &&
                    scale_x1000 <= XCLIENT_MAX_BUFFER_SCALE) {
                    w->buf_scale_x1000 = scale_x1000;
                }
            }
            int partial = 0;
            int dmg_x = 0, dmg_y = 0, dmg_w = 0, dmg_h = 0;
            int count_fps = ((msg->words[8] >> 63) & 1UL) == 0;
            if ((msg->words[8] & 0xFFFFUL) != 0 &&
                ((msg->words[8] >> 16) & 0xFFFFUL) != 0) {
                dmg_x = (int)(msg->words[7] & 0xFFFFUL);
                dmg_y = (int)((msg->words[7] >> 16) & 0xFFFFUL);
                dmg_w = (int)(msg->words[8] & 0xFFFFUL);
                dmg_h = (int)((msg->words[8] >> 16) & 0xFFFFUL);
                partial = 1;
            }
            unsigned long long _pt0 = xs_perf_ns();
            if (g_dirty) {
                render_frame(1, w->id);
                g_dirty = 0;
                drag_reset();
            } else {
                render_window_present(w, partial, dmg_x, dmg_y, dmg_w, dmg_h,
                                      count_fps);
            }
            xs_perf_note(xs_perf_ns() - _pt0);
            msg->code = 0;
            break;
        }
        case XCLIENT_OP_MOVE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            int new_x = (int)(long)msg->words[1];
            int new_y = (int)(long)msg->words[2];
            if (new_x != w->x || new_y != w->y) {
                int old_x = w->x;
                int old_y = w->y;
                if (!g_drag_dirty) {
                    drag_begin_window(w, old_x, old_y);
                    g_drag_dirty = 1;
                }
                w->x = new_x;
                w->y = new_y;
                drag_update_window(w, new_x, new_y);
            }
            break;
        }
        case XCLIENT_OP_SHOW: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            w->visible = msg->words[1] ? 1U : 0U;
            if (w->visible) {
                w->minimized = 0;
                window_raise(w);
            }
            g_dirty = 1;
            break;
        }
        case XCLIENT_OP_RESIZE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            int nw = (int)(long)msg->words[1];
            int nh = (int)(long)msg->words[2];
            if (nw <= 0 || nh <= 0) {
                msg->code = -22;
                break;
            }
            window_focus(w);
            if (window_resize_now(w, nw, nh, 1, 1)) {
                g_dirty = 1;
            }
            break;
        }
        case XCLIENT_OP_MINIMIZE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            window_minimize(w);
            break;
        }
        case XCLIENT_OP_MAXIMIZE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            window_focus(w);
            window_toggle_maximize(w);
            break;
        }
        case XCLIENT_OP_RESTORE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            window_restore(w);
            break;
        }
        case XCLIENT_OP_FULLSCREEN: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            int full = msg->words[1] ? 1 : 0;
            if (full) {
                if (!g_display_ready ||
                    !window_buf_fits(w->buf_scale_x1000, g_display_w,
                                     g_display_h)) {
                    msg->code = -22;
                    break;
                }
                w->borderless = 1;
                w->maximized = 0;
                w->minimized = 0;
                w->visible = 1;
                w->x = 0;
                w->y = 0;
                unsigned int old_w = w->width;
                unsigned int old_h = w->height;
                w->width = g_display_w;
                w->height = g_display_h;
                if (w->width != old_w || w->height != old_h) {
                    window_push_resize_event(w, old_w, old_h);
                }
                window_raise(w);
                window_focus(w);
                g_dirty = 1;
            } else {
                w->borderless = 0;
                g_dirty = 1;
            }
            break;
        }
        case XCLIENT_OP_TITLE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            unsigned long t0 = msg->words[4];
            unsigned long t1 = msg->words[5];
            int n = 0;
            for (int i = 0; i < 4; i++) {
                char c = (char)((t0 >> (8 * i)) & 0xFFU);
                if (c) w->title[n++] = c;
            }
            for (int i = 0; i < 4; i++) {
                char c = (char)((t1 >> (8 * i)) & 0xFFU);
                if (c) w->title[n++] = c;
            }
            w->title[n] = 0;
            g_dirty = 1;
            break;
        }
        case XCLIENT_OP_GET_EVENT: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            if (w->ev_tail == w->ev_head) {
                msg->code = 0;
                break;
            }
            xclient_event_t ev = w->events[w->ev_tail];
            w->ev_tail = (w->ev_tail + 1) % XSERVER_EVENT_QUEUE;
            msg->code = 1;
            memset(msg->words, 0, sizeof(msg->words));
            xserver_pack_event_words(&ev, &msg->words[0]);
            msg->words[5] = ev.window_id;
            msg->words[6] = w->buf_scale_x1000;
            break;
        }
        case XCLIENT_OP_GET_EVENTS: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            int count = 0;
            memset(msg->words, 0, sizeof(msg->words));
            while (count < 2 && w->ev_tail != w->ev_head) {
                xclient_event_t ev = w->events[w->ev_tail];
                w->ev_tail = (w->ev_tail + 1) % XSERVER_EVENT_QUEUE;
                xserver_pack_event_words(&ev, &msg->words[count * 5]);
                count++;
            }
            msg->code = count;
            break;
        }
        default:
            msg->code = -22;
            break;
    }
}

static void push_mouse_event(xserver_window_t *w, unsigned int type, int x,
                             int y, unsigned int button, int wheel) {
    if (!w) {
        return;
    }
    /* Coalesce adjacent MOUSE_MOVE events: clients only need the latest
     * pointer position, and flooding the 32-entry window queue with every
     * HID report delayed button events and hover updates. */
    if (type == XCLIENT_EVENT_MOUSE_MOVE && w->ev_head != w->ev_tail) {
        unsigned int prev =
            (w->ev_head + XSERVER_EVENT_QUEUE - 1) % XSERVER_EVENT_QUEUE;
        xclient_event_t *last = &w->events[prev];
        if (last->type == XCLIENT_EVENT_MOUSE_MOVE) {
            last->x = x;
            last->y = y;
            last->button = button;
            last->wheel = wheel;
            last->window_id = w->id;
            return;
        }
    }
    xclient_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.x = x;
    ev.y = y;
    ev.button = button;
    ev.wheel = wheel;
    window_push_event(w, &ev);
}

static int scale_mouse_delta(int delta, long long *rem) {
    if (g_display_scale == XCLIENT_SCALE_ONE) {
        *rem = 0;
        return delta;
    }
    long long num = *rem + (long long)delta * 1000LL;
    long long scale = (long long)g_display_scale;
    long long q;
    if (num >= 0) {
        q = num / scale;
    } else {
        q = -(((-num) + scale - 1) / scale);
    }
    *rem = num - q * scale;
    return (int)q;
}

static void handle_input(const oa_input_event_t *ev) {
    if (!ev) {
        return;
    }
    if (ev->type == OA_INPUT_EVENT_KEY) {
        xserver_window_t *w = window_by_id(g_focus_id);
        if (!w) {
            return;
        }
        xclient_event_t kev;
        memset(&kev, 0, sizeof(kev));
        kev.type = ev->value ? XCLIENT_EVENT_KEY_DOWN : XCLIENT_EVENT_KEY_UP;
        kev.keycode = ev->code;
        kev.pressed = ev->value ? 1U : 0U;
        kev.mods = 0;
        kev.ch = ev->code;
        window_push_event(w, &kev);
        return;
    }
    if (ev->type != OA_INPUT_EVENT_MOUSE && ev->type != OA_INPUT_EVENT_TOUCH) {
        return;
    }
    unsigned int old_buttons = g_mouse_buttons;
    int old_x = g_mouse_x;
    int old_y = g_mouse_y;
    int moved = 0;
    if (ev->type == OA_INPUT_EVENT_TOUCH) {
        /* The touch driver reports absolute coordinates in the native
         * portrait panel framebuffer space (1600x2560).  Map them through
         * the inverse output rotation into logical scene coordinates. */
        int nx = (int)ev->x;
        int ny = (int)ev->y;
        if (g_display_ready) {
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx >= (int)g_display_fb_w) nx = (int)g_display_fb_w - 1;
            if (ny >= (int)g_display_fb_h) ny = (int)g_display_fb_h - 1;
            int sx, sy;
            fb_pixel_to_scene(nx, ny, &sx, &sy);
            if (g_display_scale != XCLIENT_SCALE_ONE &&
                g_display_scale != 0) {
                sx = (int)(((long long)sx *
                            (long long)XCLIENT_SCALE_ONE) /
                           (long long)g_display_scale);
                sy = (int)(((long long)sy *
                            (long long)XCLIENT_SCALE_ONE) /
                           (long long)g_display_scale);
            }
            nx = sx;
            ny = sy;
            if (nx < 0) nx = 0;
            if (ny < 0) ny = 0;
            if (nx >= (int)g_display_w) nx = (int)g_display_w - 1;
            if (ny >= (int)g_display_h) ny = (int)g_display_h - 1;
        }
        moved = nx != old_x || ny != old_y;
        g_mouse_x = nx;
        g_mouse_y = ny;
        g_mouse_buttons = ev->value ? 1U : 0U;
    } else {
        g_mouse_x += scale_mouse_delta((int)ev->x, &g_mouse_rem_x);
        g_mouse_y += scale_mouse_delta((int)ev->y, &g_mouse_rem_y);
        if (g_display_ready) {
            if (g_mouse_x < 0) g_mouse_x = 0;
            if (g_mouse_y < 0) g_mouse_y = 0;
            if (g_mouse_x >= (int)g_display_w) g_mouse_x = (int)g_display_w - 1;
            if (g_mouse_y >= (int)g_display_h) g_mouse_y = (int)g_display_h - 1;
        }
        g_mouse_buttons = (unsigned int)ev->value & 7U;
        moved = g_mouse_x != old_x || g_mouse_y != old_y;
    }
    if (ev->wheel != 0) {
        xserver_window_t *w = window_at(g_mouse_x, g_mouse_y);
        if (w) {
            int cx, cy;
            window_content_coord(w, g_mouse_x, g_mouse_y, &cx, &cy);
            push_mouse_event(w, XCLIENT_EVENT_MOUSE_WHEEL, cx, cy,
                             g_mouse_buttons, ev->wheel);
        }
    }
    unsigned int old_left = old_buttons & 1U;
    unsigned int new_left = g_mouse_buttons & 1U;
    if (old_buttons != g_mouse_buttons) {
        static int mouse_dbg_logs;
        if (mouse_dbg_logs < 32) {
            mouse_dbg_logs++;
            xserver_window_t *dw = window_at(g_mouse_x, g_mouse_y);
            char dbg[160];
            oa_snprintf(dbg, sizeof(dbg),
                        "[xs] mouse btn %u->%u x=%d y=%d win=%u\n",
                        old_buttons, g_mouse_buttons, g_mouse_x, g_mouse_y,
                        dw ? dw->id : 0U);
            log_line(dbg);
        }
    }
    if (new_left && !old_left) {
        xserver_window_t *w = window_at(g_mouse_x, g_mouse_y);
        if (w) {
            window_focus(w);
            int button = window_button_at(w, g_mouse_x, g_mouse_y);
            int in_title =
                !window_frameless(w) &&
                g_mouse_y < w->y + XSERVER_BORDER + XSERVER_TITLE_H;
            int fw = (int)w->width + 2 * XSERVER_BORDER;
            int fh = (int)w->height + XSERVER_TITLE_H +
                     2 * XSERVER_BORDER;
            int in_corner =
                !window_frameless(w) &&
                g_mouse_x >= w->x + fw - XSERVER_RESIZE_CORNER &&
                g_mouse_y >= w->y + fh - XSERVER_RESIZE_CORNER;
            if (button == XSERVER_BTN_CLOSE) {
                xclient_event_t cev;
                memset(&cev, 0, sizeof(cev));
                cev.type = XCLIENT_EVENT_CLOSE;
                window_push_event(w, &cev);
            } else if (button == XSERVER_BTN_MAX) {
                window_toggle_maximize(w);
            } else if (button == XSERVER_BTN_MIN) {
                window_minimize(w);
            }
            if (button != XSERVER_BTN_NONE) {
                g_drag_id = 0;
                g_resize_id = 0;
                g_press_id = 0;
            } else if (!in_title && in_corner) {
                g_resize_id = w->id;
                g_resize_start_mouse_x = g_mouse_x;
                g_resize_start_mouse_y = g_mouse_y;
                g_resize_start_w = w->width;
                g_resize_start_h = w->height;
                g_drag_id = 0;
                g_press_id = 0;
            } else if (in_title) {
                g_drag_id = w->id;
                g_drag_dx = g_mouse_x - w->x;
                g_drag_dy = g_mouse_y - w->y;
                g_resize_id = 0;
                g_press_id = 0;
            } else {
                g_press_id = w->id;
                int cx, cy;
                window_content_coord(w, g_mouse_x, g_mouse_y, &cx, &cy);
                push_mouse_event(w, XCLIENT_EVENT_MOUSE_DOWN, cx, cy,
                                 XCLIENT_BUTTON_LEFT, 0);
            }
        } else {
            window_focus(0);
        }
    } else if (new_left && old_left && g_resize_id) {
        xserver_window_t *w = window_by_id(g_resize_id);
        if (!w) {
            g_resize_id = 0;
        } else {
            int dx = g_mouse_x - g_resize_start_mouse_x;
            int dy = g_mouse_y - g_resize_start_mouse_y;
            int nw = (int)g_resize_start_w + dx;
            int nh = (int)g_resize_start_h + dy;
            int cw = 1;
            int ch = 1;
            window_clamp_size(w, nw, nh, XSERVER_MIN_WINDOW_W,
                              XSERVER_MIN_WINDOW_H, &cw, &ch);
            if (cw != (int)w->width || ch != (int)w->height) {
                if (!g_drag_dirty) {
                    drag_begin_window(w, w->x, w->y);
                    g_drag_dirty = 1;
                }
                unsigned int old_w = w->width;
                unsigned int old_h = w->height;
                w->width = (unsigned int)cw;
                w->height = (unsigned int)ch;
                w->maximized = 0;
                drag_update_window(w, w->x, w->y);
                window_push_resize_event(w, old_w, old_h);
            }
        }
    } else if (new_left && old_left && g_drag_id) {
        xserver_window_t *w = window_by_id(g_drag_id);
        if (w) {
            int prev_x = w->x;
            int prev_y = w->y;
            int next_x = g_mouse_x - g_drag_dx;
            int next_y = g_mouse_y - g_drag_dy;
            if (g_display_ready) {
                if (next_x < 0) next_x = 0;
                if (next_y < 0) next_y = 0;
                if (next_x > (int)g_display_w - 40) {
                    next_x = (int)g_display_w - 40;
                }
                if (next_y > (int)g_display_h - XSERVER_TITLE_H) {
                    next_y = (int)g_display_h - XSERVER_TITLE_H;
                }
            }
            if (next_x != prev_x || next_y != prev_y) {
                if (!g_drag_dirty) {
                    drag_begin_window(w, prev_x, prev_y);
                    g_drag_dirty = 1;
                }
                w->x = next_x;
                w->y = next_y;
                drag_update_window(w, next_x, next_y);
            }
        }
    } else if (!new_left && old_left) {
        if (g_resize_id) {
            g_resize_id = 0;
        } else if (g_drag_id) {
            g_drag_id = 0;
        } else if (g_press_id) {
            xserver_window_t *w = window_by_id(g_press_id);
            if (w) {
                int cx, cy;
                window_content_coord(w, g_mouse_x, g_mouse_y, &cx, &cy);
                push_mouse_event(w, XCLIENT_EVENT_MOUSE_UP, cx, cy,
                                 XCLIENT_BUTTON_LEFT, 0);
            }
            g_press_id = 0;
        }
    }
    unsigned int other_old = old_buttons & ~1U;
    unsigned int other_new = g_mouse_buttons & ~1U;
    if (other_old != other_new) {
        xserver_window_t *w = window_at(g_mouse_x, g_mouse_y);
        if (w) {
            int cx, cy;
            window_content_coord(w, g_mouse_x, g_mouse_y, &cx, &cy);
            unsigned int changed = other_old ^ other_new;
            push_mouse_event(
                w, (other_new & changed) ? XCLIENT_EVENT_MOUSE_DOWN
                                         : XCLIENT_EVENT_MOUSE_UP,
                cx, cy, changed, 0);
        }
    }
    if (moved) {
        g_cursor_dirty = 1;
        if (!g_drag_id && !g_resize_id) {
            xserver_window_t *mw = 0;
            if ((g_mouse_buttons & 1U) && g_press_id) {
                mw = window_by_id(g_press_id);
            }
            if (!mw) {
                mw = window_at(g_mouse_x, g_mouse_y);
            }
            if (mw && mw->visible) {
                int cx, cy;
                window_content_coord(mw, g_mouse_x, g_mouse_y, &cx, &cy);
                push_mouse_event(mw, XCLIENT_EVENT_MOUSE_MOVE, cx, cy,
                                 g_mouse_buttons, 0);
            }
        }
    }
}

static int poll_usb(void) {
    int handled = 0;
    (void)input_poll();
    oa_input_event_t ev;
    while (input_read(&ev) > 0) {
        handle_input(&ev);
        handled++;
    }
    return handled;
}

int xserver_service_init(void) {
    xserver_time_resolve();
    memset(g_windows, 0, sizeof(g_windows));
    g_gpu_dev = -1;
    g_gpu_comp = 0;
    g_gpu_retry_ms = 0;
    g_gpu_logged_present = 0;
    display_setup();
    if (g_display_ready) {
        g_mouse_x = (int)g_display_w / 2;
        g_mouse_y = (int)g_display_h / 2;
    }
    (void)input_init();
    return 0;
}

int xserver_service_handle(void *msg_ptr) {
    oa_ipc_msg_t *msg = (oa_ipc_msg_t *)msg_ptr;
    if (!msg) {
        return -22;
    }
    handle_message(msg);
    return (int)msg->code;
}

static unsigned long long g_sp_poll_ns, g_sp_usb_ns, g_sp_cur_ns;
static unsigned long long g_sp_last_log_ns;
static unsigned int g_sp_n, g_sp_ev, g_sp_curf;

int xserver_service_poll(void) {
    unsigned long long _sp0 = xs_perf_ns();
    int handled = poll_usb();
    unsigned long long _sp1 = xs_perf_ns();
    unsigned long now_ms = xserver_now_ms();
    if (handled > 0 || g_cursor_dirty || g_drag_dirty) {
        g_input_active_until_ms = now_ms + 120u;
    }
    int active = g_input_active_until_ms != 0 &&
                 now_ms < g_input_active_until_ms;
    if (!g_display_ready) {
        return active;
    }
    if (!g_gpu_comp) {
        (void)xserver_gpu_init();
    }
    if (g_dirty) {
        render_frame(0, 0);
        g_dirty = 0;
        g_cursor_dirty = 0;
        drag_reset();
    } else if (g_drag_dirty) {
        int old_x = g_cursor_drawn_x;
        int old_y = g_cursor_drawn_y;
        int had_old = g_cursor_backing_valid;
        int ox0 = g_drag_old_x0;
        int oy0 = g_drag_old_y0;
        int ox1 = g_drag_old_x1;
        int oy1 = g_drag_old_y1;
        int nx0 = g_drag_new_x0;
        int ny0 = g_drag_new_y0;
        int nx1 = g_drag_new_x1;
        int ny1 = g_drag_new_y1;
        xserver_window_t *dw = window_by_id(g_drag_window_id);
        cursor_restore();
        if (dw) {
            /* Clear the uncovered old strips, then composite the full new
             * bounds (background below + the moved window) so translucent
             * rounded corners never blend over stale pixels from the window's
             * previous position. */
            composite_region_hole(ox0, oy0, ox1, oy1, nx0, ny0, nx1, ny1);
            composite_region(nx0, ny0, nx1, ny1);
        } else {
            composite_region(ox0, oy0, ox1, oy1);
        }
        g_cursor_backing_valid = 0;
        draw_cursor();
        if (dw) {
            flush_logical_rect(nx0, ny0, nx1, ny1);
        }
        flush_logical_rect(ox0, oy0, ox1, oy1);
        if (had_old) {
            cursor_flush_logical(old_x, old_y);
        }
        cursor_flush_logical(g_cursor_drawn_x, g_cursor_drawn_y);
        g_cursor_dirty = 0;
        drag_reset();
    } else if (g_cursor_dirty) {
        update_cursor_only();
        g_cursor_dirty = 0;
        g_sp_curf++;
    }
    unsigned long long _sp2 = xs_perf_ns();
    g_sp_poll_ns += _sp2 - _sp0;
    g_sp_usb_ns += _sp1 - _sp0;
    g_sp_cur_ns += _sp2 - _sp1;
    g_sp_n++;
    g_sp_ev += (unsigned int)handled;
    if (g_sp_last_log_ns == 0) g_sp_last_log_ns = _sp2;
    if (_sp2 - g_sp_last_log_ns >= 1000000000ULL &&
        (g_sp_ev > 0 || g_sp_curf > 0)) {
        char line[224];
        oa_snprintf(line, sizeof(line),
                    "[xs] poll n=%u ev=%u curf=%u usb=%lluus cur=%lluus "
                    "tot=%lluus\n",
                    g_sp_n, g_sp_ev, g_sp_curf,
                    g_sp_n ? (g_sp_usb_ns / g_sp_n) / 1000ULL : 0ULL,
                    g_sp_n ? (g_sp_cur_ns / g_sp_n) / 1000ULL : 0ULL,
                    g_sp_n ? (g_sp_poll_ns / g_sp_n) / 1000ULL : 0ULL);
        log_line(line);
        g_sp_n = g_sp_ev = g_sp_curf = 0;
        g_sp_poll_ns = g_sp_usb_ns = g_sp_cur_ns = 0;
        g_sp_last_log_ns = _sp2;
    }
    return active;
}