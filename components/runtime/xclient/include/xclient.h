/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * XWin client library ABI (EL0 user library).
 *
 * The client creates a shared-memory window surface, keeps it mapped locally
 * and asks xserver to composite/present it.  Mouse and keyboard events arrive
 * through xserver IPC; no kernel syscalls specific to windows are used.
 */

#ifndef OA_XCLIENT_H
#define OA_XCLIENT_H

#define XCLIENT_MAX_CLIENT_WINDOWS 2
/* Each window surface reserves a full 16 MiB maximum-size buffer so the
 * window manager can resize/maximize a 2048x1536x4 physical HiDPI surface
 * (12 MiB) without reallocating shared memory. */
#define XCLIENT_MAX_WINDOW_BYTES (16UL * 1024UL * 1024UL)
#define XCLIENT_WINDOW_SHM_VA 0x48800000UL
#define XCLIENT_WINDOW_SHM_STRIDE 0x1000000UL
/* Allocate a physically contiguous, non-cacheable window backing buffer so
 * the GPU can compose directly into it (see xclient_window_phys()). */
#define XCLIENT_WINDOW_FLAG_GPU_COMPAT (1U << 0)

/* Display scale is expressed in thousandths: 1000 = 1x, 2000 = 2x. */
#define XCLIENT_SCALE_ONE 1000U
#define XCLIENT_MAX_BUFFER_SCALE 4000U

/* IPC opcodes (kept in a shared header so xserver and xclient agree). */
#define XCLIENT_OP_CREATE 1
#define XCLIENT_OP_DESTROY 2
#define XCLIENT_OP_PRESENT 3
#define XCLIENT_OP_MOVE 4
#define XCLIENT_OP_SHOW 5
#define XCLIENT_OP_TITLE 6
#define XCLIENT_OP_GET_EVENT 7
#define XCLIENT_OP_RESIZE 8
#define XCLIENT_OP_MINIMIZE 9
#define XCLIENT_OP_MAXIMIZE 10
#define XCLIENT_OP_RESTORE 11
#define XCLIENT_OP_FULLSCREEN 12
#define XCLIENT_OP_DISPLAY_INFO 13
#define XCLIENT_OP_CHROME 14
#define XCLIENT_OP_DECOR 15
#define XCLIENT_OP_GET_EVENTS 16

/* Window decoration modes.  HEADED keeps the server-drawn title bar/frame
 * (optionally themed with xclient_window_set_chrome); HEADLESS removes
 * all server chrome so the client surface owns the full window and draws
 * its own top area/controls. */
#define XCLIENT_DECOR_HEADED 0
#define XCLIENT_DECOR_HEADLESS 1

#define XCLIENT_SCREENSHOT_DEFAULT_PATH "/fat/SCREEN.PNG"

/* Event types. */
#define XCLIENT_EVENT_NONE 0U
#define XCLIENT_EVENT_MOUSE_MOVE 1U
#define XCLIENT_EVENT_MOUSE_DOWN 2U
#define XCLIENT_EVENT_MOUSE_UP 3U
#define XCLIENT_EVENT_MOUSE_WHEEL 4U
#define XCLIENT_EVENT_KEY_DOWN 5U
#define XCLIENT_EVENT_KEY_UP 6U
#define XCLIENT_EVENT_FOCUS_IN 7U
#define XCLIENT_EVENT_FOCUS_OUT 8U
#define XCLIENT_EVENT_CLOSE 9U
#define XCLIENT_EVENT_RESIZE 10U
#define XCLIENT_EVENT_MAXIMIZE 11U
#define XCLIENT_EVENT_RESTORE 12U
#define XCLIENT_EVENT_MINIMIZE 13U

#define XCLIENT_BUTTON_LEFT 1U
#define XCLIENT_BUTTON_RIGHT 2U
#define XCLIENT_BUTTON_MIDDLE 4U

typedef unsigned int xclient_window_t;

typedef struct xclient_event {
    unsigned int type;
    unsigned int window_id;
    int x;
    int y;
    unsigned int button;
    int wheel;
    unsigned int keycode;
    unsigned int pressed;
    unsigned int mods;
    unsigned int ch;
    /* Geometry payload for RESIZE / MAXIMIZE / RESTORE / MINIMIZE events. */
    unsigned int width;
    unsigned int height;
    unsigned int old_width;
    unsigned int old_height;
    /* Client buffer scale in thousandths (1000 = 1x, 2000 = 2x). */
    unsigned int scale;
} xclient_event_t;

typedef struct {
    unsigned int logical_w;
    unsigned int logical_h;
    unsigned int phys_w;
    unsigned int phys_h;
    unsigned int scale_x1000;
    /* Scanout framebuffer geometry/physical address reported by xserver.
     * Clients with device capability map it to capture the composited
     * screen locally (PNG encoding stays in xclient). */
    unsigned int fb_phys;
    unsigned int fb_size;
    unsigned int pitch;
    unsigned int bpp;
} xclient_display_info_t;

/* Colors for a server-managed window frame/title bar, supplied by the
 * client so app windows can match the desktop theme.  Values are packed
 * 0xAARRGGBB; the alpha byte is ignored (frame pixels are opaque). */
typedef struct {
    unsigned int title_top_focus;
    unsigned int title_bottom_focus;
    unsigned int title_top_idle;
    unsigned int title_bottom_idle;
    unsigned int border_focus;
    unsigned int border_idle;
    unsigned int text_focus;
    unsigned int text_idle;
    unsigned int button_min;
    unsigned int button_max;
    unsigned int button_close;
    unsigned int button_idle;
    unsigned int glyph;
    unsigned int shadow;
} xclient_window_chrome_t;

int xclient_connect(void);
void xclient_disconnect(void);
int xclient_connected(void);

/* Queries the xserver logical/physical output geometry, output scale and
 * scanout framebuffer location. */
int xclient_display_info(xclient_display_info_t *out);

/* Captures the window's rendered client buffer as an uncompressed RGB PNG
 * through the local shared-memory surface (no xserver round trip).  The
 * default path is XCLIENT_SCREENSHOT_DEFAULT_PATH under the root filesystem
 * mount (/fat, i.e. the SD card root); the VFS ramfs root only holds small
 * config files.  Returns 0 on success, negative on error. */
int xclient_window_screenshot(xclient_window_t win, const char *path);
/* Capture the xserver scanout framebuffer (all composited windows) as PNG.
 * The client maps the display framebuffer locally and encodes it itself. */
int xclient_screen_screenshot(const char *path);
/* Captures only the window-local logical rectangle (x, y, w, h) of the
 * window's rendered surface.  Out-of-bounds edges are clipped; w == 0 or
 * h == 0 captures the full window. */
int xclient_window_screenshot_rect(xclient_window_t win, const char *path,
                                   int x, int y, unsigned int w,
                                   unsigned int h);

/* Legacy client: logical pixels == buffer pixels (buffer_scale = 1000); the
 * xserver upscales it onto a HiDPI output. */
xclient_window_t xclient_window_create(int x, int y, unsigned int width,
                                       unsigned int height, const char *title);
/* HiDPI-aware client: creates a window of logical `width x height`; its
 * shared pixel buffer is ceil(width * buffer_scale / 1000) physical pixels
 * wide (and likewise high), addressed by framebuffer/stride accessors. */
xclient_window_t xclient_window_create_hidpi(int x, int y,
                                             unsigned int width,
                                             unsigned int height,
                                             unsigned int buffer_scale_x1000,
                                             const char *title);
xclient_window_t xclient_window_create_hidpi_ex(int x, int y,
                                                unsigned int width,
                                                unsigned int height,
                                                unsigned int buffer_scale_x1000,
                                                unsigned int flags,
                                                const char *title);
int xclient_window_destroy(xclient_window_t win);
void *xclient_window_framebuffer(xclient_window_t win);
/* Physical base of the window buffer, or 0 when it is not contiguous. */
unsigned long long xclient_window_phys(xclient_window_t win);
unsigned int xclient_window_width(xclient_window_t win);
unsigned int xclient_window_height(xclient_window_t win);
unsigned int xclient_window_buffer_width(xclient_window_t win);
unsigned int xclient_window_buffer_height(xclient_window_t win);
unsigned int xclient_window_stride(xclient_window_t win);
unsigned int xclient_window_buffer_scale(xclient_window_t win);
int xclient_window_present(xclient_window_t win);
/* Present only a window-local logical damage rectangle (x/y/w/h).  The
 * xserver refreshes just that region and avoids re-rotating the whole
 * window surface for small UI updates.  Zero-sized rectangles fall back to a
 * full-window present. */
int xclient_window_present_rect(xclient_window_t win, int x, int y,
                                unsigned int w, unsigned int h);
#define XCLIENT_PRESENT_FLAG_NO_FPS 1U
int xclient_window_present_rect_flags(xclient_window_t win, int x, int y,
                                      unsigned int w, unsigned int h,
                                      unsigned int flags);
int xclient_window_move(xclient_window_t win, int x, int y);
int xclient_window_show(xclient_window_t win, int show);
int xclient_window_set_title(xclient_window_t win, const char *title);
/* Overrides the server-drawn title bar/frame palette for this window. */
int xclient_window_set_chrome(xclient_window_t win,
                              const xclient_window_chrome_t *chrome);
/* Selects headed (server frame, themeable) or headless (no server chrome,
 * client renders the whole window including its top area) decoration. */
int xclient_window_set_decor(xclient_window_t win, int mode);
/* Request a window-manager resize (clamped to screen limits); the final
 * dimensions arrive through XCLIENT_EVENT_RESIZE and update the local
 * xclient_window_width()/height() accessors. */
int xclient_window_resize(xclient_window_t win, unsigned int width,
                          unsigned int height);
int xclient_window_minimize(xclient_window_t win);
int xclient_window_maximize(xclient_window_t win);
int xclient_window_restore(xclient_window_t win);
/* Desktop-shell mode: borderless window covering the whole screen. */
int xclient_window_set_fullscreen(xclient_window_t win, int fullscreen);

/* Returns 1 when an event was returned, 0 when the queue is empty, <0 on
 * invalid window/IPC error. */
int xclient_poll_event(xclient_window_t win, xclient_event_t *event);
/* Drain up to max_events (max 2) with a single IPC round trip.  Returns the
 * number of events filled, 0 when empty, or a negative error. */
int xclient_poll_events(xclient_window_t win, xclient_event_t *events,
                        int max_events);

#endif /* OA_XCLIENT_H */
