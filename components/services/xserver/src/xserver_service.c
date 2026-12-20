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

#include "mk.h"
#include "display.h"
#include "libuser.h"
#include "usb_hid.h"
#include "xclient.h"
#include "xfont.h"
#include "xserver_service.h"

#define XSERVER_MAX_WINDOWS 4
#define XSERVER_TITLE_H 18
#define XSERVER_BORDER 1
#define XSERVER_BUTTON_SIZE 10
#define XSERVER_BUTTON_GAP 2
#define XSERVER_BUTTON_MARGIN 4
#define XSERVER_MIN_WINDOW_W 64
#define XSERVER_MIN_WINDOW_H 64
#define XSERVER_RESIZE_CORNER 16
#define XSERVER_WINDOW_SLOT_VA 0x48800000UL
#define XSERVER_WINDOW_SLOT_SIZE 0x300000UL
#define XSERVER_EVENT_QUEUE 32

typedef struct {
    unsigned int used;
    unsigned int id;
    unsigned int visible;
    int x;
    int y;
    unsigned int width;
    unsigned int height;
    /* Client surface dimensions currently valid in the shared framebuffer;
     * differs from width/height while a resize is being acknowledged. */
    unsigned int surf_w;
    unsigned int surf_h;
    unsigned int maximized;
    unsigned int minimized;
    unsigned int borderless;
    int restore_x;
    int restore_y;
    unsigned int restore_w;
    unsigned int restore_h;
    unsigned int z;
    unsigned int shm_id;
    unsigned long shm_va;
    unsigned int shm_mapped;
    unsigned char *fb;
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
static unsigned int g_mouse_buttons;
static int g_display_ready;
static int g_display_dev = -1;
static unsigned int *g_display_fb;
static unsigned int g_display_w;
static unsigned int g_display_h;
static unsigned int g_display_pitch;
static unsigned int g_display_bpp;
static int g_dirty;
static int g_cursor_dirty;
static int g_cursor_drawn_x;
static int g_cursor_drawn_y;
static int g_cursor_backing_valid;
static unsigned int g_cursor_backing[16][16];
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

static void log_line(const char *text) {
    oa_puts(text);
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

static void window_content_coord(const xserver_window_t *w, int mx, int my,
                                 int *cx, int *cy) {
    int bx = w->borderless ? 0 : XSERVER_BORDER;
    int by = w->borderless ? 0 : XSERVER_TITLE_H + XSERVER_BORDER;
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
    if (w->borderless) {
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
    if (w->borderless) {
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
        int fw = w->borderless ? (int)w->width
                               : (int)w->width + 2 * XSERVER_BORDER;
        int fh = w->borderless
                     ? (int)w->height
                     : (int)w->height + XSERVER_TITLE_H + 2 * XSERVER_BORDER;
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
    unsigned long long max_pixels =
        (unsigned long long)(XCLIENT_MAX_WINDOW_BYTES / 4UL);
    if ((unsigned long long)nw * (unsigned long long)nh > max_pixels) {
        nh = (int)(max_pixels / (unsigned long long)nw);
        if (nh < 1) {
            nh = 1;
            nw = (int)max_pixels;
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

static void display_setup(void) {
    g_display_ready = 0;
    int dev = display_open(0);
    if (dev < 0) {
        log_line("[xserver] display open failed\n");
        return;
    }
    g_display_dev = dev;
    display_info_t info;
    memset(&info, 0, sizeof(info));
    if (display_info(dev, &info) != 0) {
        log_line("[xserver] display info failed\n");
        return;
    }
    unsigned long map_size = 720000UL;
    void *fb = display_map(dev, &map_size);
    if (!fb || info.width == 0 || info.height == 0 || info.pitch == 0 ||
        info.bpp != 32U) {
        log_line("[xserver] display map failed\n");
        return;
    }
    g_display_fb = (unsigned int *)fb;
    g_display_w = info.width;
    g_display_h = info.height;
    g_display_pitch = info.pitch;
    g_display_bpp = info.bpp;
    clip_full();
    g_display_ready = 1;
    char line[96];
    oa_snprintf(line, sizeof(line), "[xserver] display %dx%d bpp=%d\n",
                (int)info.width, (int)info.height, (int)info.bpp);
    oa_puts(line);
}

static void fill_rect(int x, int y, int w, int h, unsigned int color) {
    if (!g_display_ready || !w || !h) {
        return;
    }
    int x1 = x + w;
    int y1 = y + h;
    if (x < g_clip_x0) x = g_clip_x0;
    if (y < g_clip_y0) y = g_clip_y0;
    if (x1 > g_clip_x1) x1 = g_clip_x1;
    if (y1 > g_clip_y1) y1 = g_clip_y1;
    if (x >= x1 || y >= y1) {
        return;
    }
    for (int py = y; py < y1; py++) {
        unsigned int *row = g_display_fb + (unsigned long)py * (g_display_pitch / 4UL);
        for (int px = x; px < x1; px++) {
            row[px] = color;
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
    int x0 = 0;
    int y0 = 0;
    int x1 = dw;
    int y1 = dh;
    if (dx < g_clip_x0) {
        x0 = g_clip_x0 - dx;
    }
    if (dy < g_clip_y0) {
        y0 = g_clip_y0 - dy;
    }
    if (dx + x1 > g_clip_x1) {
        x1 = g_clip_x1 - dx;
    }
    if (dy + y1 > g_clip_y1) {
        y1 = g_clip_y1 - dy;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (int y = y0; y < y1; y++) {
        int sy = (int)(((unsigned long long)y * (unsigned long long)sh) /
                       (unsigned long long)dh);
        if (sy < 0) sy = 0;
        if (sy >= sh) sy = sh - 1;
        const unsigned int *src =
            (const unsigned int *)(w->fb +
                (unsigned long)sy * (unsigned long)sw * 4UL);
        unsigned int *dst =
            g_display_fb +
            (unsigned long)(dy + y) * (g_display_pitch / 4UL) +
            (unsigned long)dx;
        if (sw == dw && sh == dh) {
            for (int x = x0; x < x1; x++) {
                dst[x] = src[x];
            }
        } else {
            unsigned long long num =
                (unsigned long long)x0 * (unsigned long long)sw;
            int sx = (int)(num / (unsigned long long)dw);
            unsigned long long acc = num % (unsigned long long)dw;
            for (int x = x0; x < x1; x++) {
                if (sx < 0) sx = 0;
                if (sx >= sw) sx = sw - 1;
                dst[x] = src[sx];
                acc += (unsigned long long)sw;
                while (acc >= (unsigned long long)dw) {
                    acc -= (unsigned long long)dw;
                    sx++;
                }
            }
        }
    }
}
static void cursor_flush_rect(int x, int y, int w, int h) {
    if (!g_display_ready || g_display_dev < 0) {
        return;
    }
    int x0 = x;
    int y0 = y;
    int x1 = x + w;
    int y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)g_display_w) x1 = (int)g_display_w;
    if (y1 > (int)g_display_h) y1 = (int)g_display_h;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    if (display_flush_rect(g_display_dev, (unsigned int)x0, (unsigned int)y0,
                           (unsigned int)(x1 - x0),
                           (unsigned int)(y1 - y0)) != 0) {
        (void)display_flush(g_display_dev);
    }
}

static void cursor_restore(void) {
    if (!g_display_ready || !g_cursor_backing_valid || !g_display_fb) {
        g_cursor_backing_valid = 0;
        return;
    }
    for (int y = 0; y < 16; y++) {
        int py = g_cursor_drawn_y + y;
        if (py < 0 || py >= (int)g_display_h) {
            continue;
        }
        unsigned int *row =
            g_display_fb + (unsigned long)py * (g_display_pitch / 4UL);
        for (int x = 0; x < 16; x++) {
            int px = g_cursor_drawn_x + x;
            if (px < 0 || px >= (int)g_display_w) {
                continue;
            }
            row[px] = g_cursor_backing[y][x];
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
    /* Snapshot the pixels underneath the cursor so a cursor-only update can
     * restore the old position without recompositing the whole desktop. */
    for (int y = 0; y < 16; y++) {
        int py = g_mouse_y + y;
        unsigned int *row = 0;
        if (py >= 0 && py < (int)g_display_h) {
            row = g_display_fb +
                  (unsigned long)py * (g_display_pitch / 4UL);
        }
        for (int x = 0; x < 16; x++) {
            int px = g_mouse_x + x;
            if (row && px >= 0 && px < (int)g_display_w) {
                g_cursor_backing[y][x] = row[px];
            } else {
                g_cursor_backing[y][x] = 0;
            }
        }
    }
    g_cursor_drawn_x = g_mouse_x;
    g_cursor_drawn_y = g_mouse_y;
    g_cursor_backing_valid = 1;
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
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
        cursor_flush_rect(old_x, old_y, 16, 16);
    }
    cursor_flush_rect(g_cursor_drawn_x, g_cursor_drawn_y, 16, 16);
}

static void draw_window(xserver_window_t *w, int focused) {
    if (w->borderless) {
        blit_window(w, w->x, w->y);
        return;
    }
    int fx = w->x;
    int fy = w->y;
    int fw = (int)w->width + 2 * XSERVER_BORDER;
    int fh = (int)w->height + XSERVER_TITLE_H + 2 * XSERVER_BORDER;
    /* shadow */
    fill_rect(fx + 3, fy + 4, fw, fh, 0xff05080dU);
    unsigned int border = focused ? 0xff4a7bd0U : 0xff263244U;
    unsigned int title_top = focused ? 0xff2d568fU : 0xff1e2938U;
    unsigned int title_bottom = focused ? 0xff1d355cU : 0xff151d29U;
    unsigned int text_color = focused ? 0xfff3f7ffU : 0xffaeb9ccU;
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
    unsigned int glyph = 0xffffffffU;
    /* minimize */
    fill_rect(min_x, by, bs, bs, focused ? 0xffb08a2eU : 0xff4a5568U);
    fill_rect(min_x + 2, by + 5, 6, 2, glyph);
    /* maximize / restore */
    fill_rect(max_x, by, bs, bs, focused ? 0xff2f855aU : 0xff4a5568U);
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
    fill_rect(close_x, by, bs, bs, focused ? 0xffb84a4aU : 0xff4a5568U);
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
    unsigned long pixels = (unsigned long)g_display_w * g_display_h;
    for (unsigned long i = 0; i < pixels; i++) {
        unsigned int v = g_display_fb[
            (unsigned long)(i / g_display_w) * (g_display_pitch / 4UL) +
            (i % g_display_w)];
        hash ^= v & 0xFFU;
        hash *= 16777619U;
        hash ^= (v >> 8) & 0xFFU;
        hash *= 16777619U;
        hash ^= (v >> 16) & 0xFFU;
        hash *= 16777619U;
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
            if (!w->used || !w->visible || w->z == 0) {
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
    unsigned int sum = screen_checksum();
    char line[128];
    oa_snprintf(line, sizeof(line),
                "[xserver] present id=%d checksum=%x\n",
                (int)present_id, (unsigned int)sum);
    oa_puts(line);
    g_present_count++;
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
    if (g_display_dev >= 0) {
        (void)mk_cache_flush((unsigned long)g_display_fb,
                             (unsigned long)g_display_pitch *
                                 (unsigned long)g_display_h);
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
static void render_window_present(xserver_window_t *w) {
    if (!g_display_ready || !w) {
        return;
    }
    if (!w->visible) {
        log_present_checksum(w->id);
        return;
    }
    int old_cx = g_cursor_drawn_x;
    int old_cy = g_cursor_drawn_y;
    int had_old = g_cursor_backing_valid;
    cursor_restore();
    int x0, y0, x1, y1;
    window_bounds(w, w->x, w->y, &x0, &y0, &x1, &y1);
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
        draw_window_overlay(w);
    } else {
        composite_region(x0, y0, x1, y1);
    }
    clip_full();
    g_cursor_backing_valid = 0;
    draw_cursor();
    cursor_flush_rect(x0, y0, x1 - x0, y1 - y0);
    if (had_old) {
        cursor_flush_rect(old_cx, old_cy, 16, 16);
    }
    cursor_flush_rect(g_cursor_drawn_x, g_cursor_drawn_y, 16, 16);
    log_present_checksum(w->id);
}

static void handle_create(mk_msg_t *msg) {
    xserver_window_t *w = window_alloc();
    if (!w) {
        msg->code = -12;
        return;
    }
    unsigned int width = (unsigned int)msg->words[2];
    unsigned int height = (unsigned int)msg->words[3];
    if (width == 0 || height == 0 ||
        (unsigned long)width * (unsigned long)height * 4UL >
            XCLIENT_MAX_WINDOW_BYTES) {
        msg->code = -22;
        return;
    }
    if (msg->cap == 0) {
        msg->code = -22;
        return;
    }
    unsigned int kind = 0, object = 0, rights = 0;
    if (mk_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != MK_CAP_OBJ_SHM) {
        msg->code = -22;
        return;
    }
    int slot = (int)(w - g_windows);
    unsigned long va = XSERVER_WINDOW_SLOT_VA +
                       (unsigned long)slot * XSERVER_WINDOW_SLOT_SIZE;
    if (mk_shm_map((long)object, va, MK_SHM_READ | MK_SHM_WRITE) != 0) {
        msg->code = -12;
        return;
    }
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->id = g_next_window_id++;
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
    w->surf_w = width;
    w->surf_h = height;
    w->z = ++g_z_counter;
    w->shm_id = object;
    w->shm_va = va;
    w->shm_mapped = 1;
    w->fb = (unsigned char *)va;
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

static void handle_destroy(mk_msg_t *msg) {
    unsigned int id = (unsigned int)msg->words[0];
    xserver_window_t *w = window_by_id(id);
    if (!w) {
        msg->code = -22;
        return;
    }
    if (w->shm_mapped) {
        (void)mk_shm_unmap((long)w->shm_id, w->shm_va);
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

static void handle_message(mk_msg_t *msg) {
    msg->code = 0;
    switch ((unsigned int)msg->label) {
        case XCLIENT_OP_CREATE:
            handle_create(msg);
            break;
        case XCLIENT_OP_DESTROY:
            handle_destroy(msg);
            break;
        case XCLIENT_OP_PRESENT: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            unsigned int sw = (unsigned int)msg->words[1];
            unsigned int sh = (unsigned int)msg->words[2];
            if (sw > 0 && sh > 0 &&
                (unsigned long)sw * (unsigned long)sh * 4UL <=
                    XCLIENT_MAX_WINDOW_BYTES) {
                w->surf_w = sw;
                w->surf_h = sh;
            }
            if (g_dirty) {
                render_frame(1, w->id);
                g_dirty = 0;
                drag_reset();
            } else {
                render_window_present(w);
            }
            msg->code = 0;
            break;
        }
        case XCLIENT_OP_MOVE: {
            xserver_window_t *w = window_by_id((unsigned int)msg->words[0]);
            if (!w) {
                msg->code = -22;
                break;
            }
            w->x = (int)(long)msg->words[1];
            w->y = (int)(long)msg->words[2];
            g_dirty = 1;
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
                    (unsigned long)g_display_w * (unsigned long)g_display_h *
                            4UL >
                        XCLIENT_MAX_WINDOW_BYTES) {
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
            msg->words[0] = ev.type;
            msg->words[5] = ev.window_id;
            if (ev.type == XCLIENT_EVENT_MOUSE_MOVE ||
                ev.type == XCLIENT_EVENT_MOUSE_DOWN ||
                ev.type == XCLIENT_EVENT_MOUSE_UP ||
                ev.type == XCLIENT_EVENT_MOUSE_WHEEL) {
                msg->words[1] = (unsigned long)(long)ev.x;
                msg->words[2] = (unsigned long)(long)ev.y;
                msg->words[3] = ev.button;
                msg->words[4] = (unsigned long)(long)ev.wheel;
            } else if (event_is_geometry(ev.type)) {
                msg->words[1] = ev.width;
                msg->words[2] = ev.height;
                msg->words[3] = ev.old_width;
                msg->words[4] = ev.old_height;
            } else {
                msg->words[1] = ev.keycode;
                msg->words[2] = ev.pressed;
                msg->words[3] = ev.mods;
                msg->words[4] = ev.ch;
            }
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
    xclient_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.x = x;
    ev.y = y;
    ev.button = button;
    ev.wheel = wheel;
    window_push_event(w, &ev);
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
    if (ev->type != OA_INPUT_EVENT_MOUSE) {
        return;
    }
    unsigned int old_buttons = g_mouse_buttons;
    g_mouse_x += ev->x;
    g_mouse_y += ev->y;
    if (g_display_ready) {
        if (g_mouse_x < 0) g_mouse_x = 0;
        if (g_mouse_y < 0) g_mouse_y = 0;
        if (g_mouse_x >= (int)g_display_w) g_mouse_x = (int)g_display_w - 1;
        if (g_mouse_y >= (int)g_display_h) g_mouse_y = (int)g_display_h - 1;
    }
    g_mouse_buttons = (unsigned int)ev->value & 7U;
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
    if (new_left && !old_left) {
        xserver_window_t *w = window_at(g_mouse_x, g_mouse_y);
        if (w) {
            window_focus(w);
            int button = window_button_at(w, g_mouse_x, g_mouse_y);
            int in_title =
                !w->borderless &&
                g_mouse_y < w->y + XSERVER_BORDER + XSERVER_TITLE_H;
            int fw = (int)w->width + 2 * XSERVER_BORDER;
            int fh = (int)w->height + XSERVER_TITLE_H +
                     2 * XSERVER_BORDER;
            int in_corner =
                !w->borderless &&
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
    if (ev->x != 0 || ev->y != 0) {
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

static void poll_usb(void) {
    (void)usb_hid_poll();
    oa_input_event_t ev;
    while (usb_hid_read_event(&ev) > 0) {
        handle_input(&ev);
    }
}

int xserver_service_init(void) {
    memset(g_windows, 0, sizeof(g_windows));
    display_setup();
    if (g_display_ready) {
        g_mouse_x = (int)g_display_w / 2;
        g_mouse_y = (int)g_display_h / 2;
    }
    (void)usb_hid_init();
    return 0;
}

int xserver_service_handle(void *msg_ptr) {
    mk_msg_t *msg = (mk_msg_t *)msg_ptr;
    if (!msg) {
        return -22;
    }
    handle_message(msg);
    return (int)msg->code;
}

void xserver_service_poll(void) {
    poll_usb();
    if (!g_display_ready) {
        return;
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
            /* Draw the new window position first so the window body is
             * continuously present, then restore only the old strips not
             * covered by it.  Doing the hole composite first briefly leaves
             * the window missing its edge/content on the single-buffered
             * framebuffer. */
            draw_window_overlay(dw);
            int fw = (int)dw->width + 2 * XSERVER_BORDER;
            int fh = (int)dw->height + XSERVER_TITLE_H +
                     2 * XSERVER_BORDER;
            composite_region_hole(ox0, oy0, ox1, oy1, dw->x, dw->y,
                                  dw->x + fw, dw->y + fh);
        } else {
            composite_region(ox0, oy0, ox1, oy1);
        }
        g_cursor_backing_valid = 0;
        draw_cursor();
        if (dw) {
            cursor_flush_rect(nx0, ny0, nx1 - nx0, ny1 - ny0);
        }
        cursor_flush_rect(ox0, oy0, ox1 - ox0, oy1 - oy0);
        if (had_old) {
            cursor_flush_rect(old_x, old_y, 16, 16);
        }
        cursor_flush_rect(g_cursor_drawn_x, g_cursor_drawn_y, 16, 16);
        g_cursor_dirty = 0;
        drag_reset();
    } else if (g_cursor_dirty) {
        update_cursor_only();
        g_cursor_dirty = 0;
    }
}
