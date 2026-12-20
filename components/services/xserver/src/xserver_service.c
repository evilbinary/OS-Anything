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
#define XSERVER_WINDOW_SLOT_VA 0x48700000UL
#define XSERVER_WINDOW_SLOT_SIZE 0x40000UL
#define XSERVER_EVENT_QUEUE 16

typedef struct {
    unsigned int used;
    unsigned int id;
    unsigned int visible;
    int x;
    int y;
    unsigned int width;
    unsigned int height;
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

static void window_bounds(const xserver_window_t *w, int x, int y,
                          int *x0, int *y0, int *x1, int *y1) {
    int fw = (int)w->width + 2 * XSERVER_BORDER;
    int fh = (int)w->height + XSERVER_TITLE_H + 2 * XSERVER_BORDER;
    *x0 = x;
    *y0 = y;
    /* Include the +3/+4 offset shadow drawn to the right/bottom. */
    *x1 = x + fw + 3;
    *y1 = y + fh + 4;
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
        int fw = (int)w->width + 2 * XSERVER_BORDER;
        int fh = (int)w->height + XSERVER_TITLE_H + 2 * XSERVER_BORDER;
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
    if (w->width == 0 || w->height == 0) {
        return;
    }
    int x0 = 0;
    int y0 = 0;
    int x1 = (int)w->width;
    int y1 = (int)w->height;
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
        const unsigned int *src =
            (const unsigned int *)(w->fb + (unsigned long)y * w->width * 4UL);
        unsigned int *dst =
            g_display_fb + (unsigned long)(dy + y) * (g_display_pitch / 4UL) +
            (unsigned long)dx;
        for (int x = x0; x < x1; x++) {
            dst[x] = src[x];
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
    /* 16x16 arrow cursor ported from duck/modules/xwin/xrender.c:
     * 0 = transparent, black outline, white interior. */
    static const unsigned int cursor_arrow[16][16] = {
        {0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFFFFFFFF, 0xFF000000, 0xFFFFFFFF, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFFFFFFFF, 0xFF000000, 0, 0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0xFF000000, 0, 0, 0, 0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {0xFF000000, 0, 0, 0, 0, 0, 0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0, 0, 0},
        {0, 0, 0, 0, 0, 0, 0, 0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0, 0},
        {0, 0, 0, 0, 0, 0, 0, 0, 0xFF000000, 0xFF000000, 0, 0, 0, 0, 0, 0},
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
            unsigned int color = cursor_arrow[y][x];
            if (color != 0) {
                fill_rect(g_mouse_x + x, g_mouse_y + y, 1, 1, color);
            }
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
    /* close button glyph */
    int bx = fx + fw - 16;
    int by = fy + 5;
    fill_rect(bx, by, 8, 8, focused ? 0xffb84a4aU : 0xff4a5568U);
    fill_rect(bx + 2, by + 3, 4, 1, 0xffffffffU);
    fill_rect(bx + 3, by + 2, 1, 4, 0xffffffffU);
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
        unsigned int sum = screen_checksum();
        char line[128];
        oa_snprintf(line, sizeof(line),
                    "[xserver] present id=%d checksum=%x\n",
                    (int)present_id, (unsigned int)sum);
        oa_puts(line);
        g_present_count++;
    }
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
            render_frame(1, w->id);
            g_dirty = 0;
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
                window_raise(w);
            }
            g_dirty = 1;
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
            push_mouse_event(w, XCLIENT_EVENT_MOUSE_WHEEL,
                             g_mouse_x - w->x - XSERVER_BORDER,
                             g_mouse_y - w->y - XSERVER_TITLE_H - XSERVER_BORDER,
                             g_mouse_buttons, ev->wheel);
        }
    }
    unsigned int old_left = old_buttons & 1U;
    unsigned int new_left = g_mouse_buttons & 1U;
    if (new_left && !old_left) {
        xserver_window_t *w = window_at(g_mouse_x, g_mouse_y);
        if (w) {
            window_focus(w);
            if (g_mouse_y < w->y + XSERVER_BORDER + XSERVER_TITLE_H) {
                g_drag_id = w->id;
                g_drag_dx = g_mouse_x - w->x;
                g_drag_dy = g_mouse_y - w->y;
            } else {
                g_press_id = w->id;
                int cx = g_mouse_x - w->x - XSERVER_BORDER;
                int cy = g_mouse_y - w->y - XSERVER_TITLE_H - XSERVER_BORDER;
                if (cx < 0) cx = 0;
                if (cy < 0) cy = 0;
                if (cx >= (int)w->width) cx = (int)w->width - 1;
                if (cy >= (int)w->height) cy = (int)w->height - 1;
                push_mouse_event(w, XCLIENT_EVENT_MOUSE_DOWN, cx, cy,
                                 XCLIENT_BUTTON_LEFT, 0);
            }
        } else {
            window_focus(0);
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
        if (g_drag_id) {
            g_drag_id = 0;
        } else if (g_press_id) {
            xserver_window_t *w = window_by_id(g_press_id);
            if (w) {
                int cx = g_mouse_x - w->x - XSERVER_BORDER;
                int cy = g_mouse_y - w->y - XSERVER_TITLE_H - XSERVER_BORDER;
                if (cx < 0) cx = 0;
                if (cy < 0) cy = 0;
                if (cx >= (int)w->width) cx = (int)w->width - 1;
                if (cy >= (int)w->height) cy = (int)w->height - 1;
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
            int cx = g_mouse_x - w->x - XSERVER_BORDER;
            int cy = g_mouse_y - w->y - XSERVER_TITLE_H - XSERVER_BORDER;
            if (cx < 0) cx = 0;
            if (cy < 0) cy = 0;
            if (cx >= (int)w->width) cx = (int)w->width - 1;
            if (cy >= (int)w->height) cy = (int)w->height - 1;
            unsigned int changed = other_old ^ other_new;
            push_mouse_event(
                w, (other_new & changed) ? XCLIENT_EVENT_MOUSE_DOWN
                                         : XCLIENT_EVENT_MOUSE_UP,
                cx, cy, changed, 0);
        }
    }
    if (ev->x != 0 || ev->y != 0) {
        g_cursor_dirty = 1;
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
