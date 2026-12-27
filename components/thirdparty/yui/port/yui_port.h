/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Public port API for running the third-party YUI engine on OS-Anything.
 */

#ifndef OA_YUI_PORT_H
#define OA_YUI_PORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int (*oa_yui_write_fn)(const void *data, unsigned long len, void *ctx);
typedef void (*oa_yui_click_fn)(const char *id, void *user);

/* Backend kinds.  Values match the internal backend_os mode so callers can
 * compare oa_yui_current_backend()/oa_yui_backend_mode() directly. */
typedef enum {
    OA_YUI_BACKEND_NONE = 0,
    OA_YUI_BACKEND_MEMORY = 1,
    OA_YUI_BACKEND_DISPLAY = 2,
    OA_YUI_BACKEND_XCLIENT = 3
} oa_yui_backend_t;

/* Normalized input event delivered by the active backend (xclient). */
typedef struct oa_yui_input_event {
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
    /* Keep this tail layout identical to xclient_event_t (xclient ABI). */
    unsigned int width;
    unsigned int height;
    unsigned int old_width;
    unsigned int old_height;
} oa_yui_input_event_t;

/* Initialize YUI, parse JSON UI description, lay out against the memory
 * framebuffer (XRGB8888, stride = width pixels) and prepare rendering. */
int oa_yui_init(const char *json, int width, int height, void *framebuffer,
                unsigned long framebuffer_bytes);

/* Same as oa_yui_init, but renders directly to a 32bpp display.v1 device.
 * Returns a negative error (e.g. -ENOSYS) when no usable display exists. */
int oa_yui_init_display(const char *json, const char *display_name);

/* Initialize YUI on an explicitly selected runtime backend.
 *
 * OA_YUI_BACKEND_MEMORY uses framebuffer/width/height.
 * OA_YUI_BACKEND_DISPLAY opens display_name (NULL selects display 0).
 * OA_YUI_BACKEND_XCLIENT creates an xserver window titled `title` using
 * width/height; it requires the xclient library to be linked.
 *
 * Optional configuration for the other backends (for example a memory
 * framebuffer alongside an xclient init) is remembered so that a later
 * oa_yui_switch_backend() can switch to it without re-parsing the UI JSON. */
int oa_yui_init_backend(const char *json, oa_yui_backend_t backend,
                        int width, int height, void *framebuffer,
                        unsigned long framebuffer_bytes,
                        const char *display_name, const char *title);

/* Convenience wrapper for OA_YUI_BACKEND_XCLIENT. */
int oa_yui_init_xclient(const char *json, int width, int height,
                        const char *title);

/* File-based variants: read the JSON UI description from the guest VFS. */
int oa_yui_init_file(const char *json_path, int width, int height,
                     void *framebuffer, unsigned long framebuffer_bytes);
int oa_yui_init_file_backend(const char *json_path, oa_yui_backend_t backend,
                             int width, int height, void *framebuffer,
                             unsigned long framebuffer_bytes,
                             const char *display_name, const char *title);

/* Switch to another backend at runtime while keeping the parsed UI Layer
 * tree and click handlers intact.  On failure the previous backend is
 * restored when possible and a negative error is returned. */
int oa_yui_switch_backend(oa_yui_backend_t backend);
int oa_yui_set_backend(oa_yui_backend_t backend);

/* Current backend kind / human-readable name. */
int oa_yui_current_backend(void);
const char *oa_yui_backend_name(oa_yui_backend_t backend);
/* Make the active xclient window borderless/fullscreen (desktop shell). */
int oa_yui_set_fullscreen(int fullscreen);

/* Poll backend input events (mouse/keyboard delivered by xserver when the
 * xclient backend is active).  Returns the number of events stored at
 * `events` (0 when none), or a negative error. */
int oa_yui_poll_events(oa_yui_input_event_t *events, int max_events);
int oa_yui_poll_event(oa_yui_input_event_t *event);

/* Dispatch one raw xclient-style input event into the YUI Layer tree. */
int oa_yui_dispatch_event(const oa_yui_input_event_t *event);
/* Convenience event injection helpers (same effect as xclient events). */
int oa_yui_pointer_move(int x, int y);
int oa_yui_mouse_button(int x, int y, unsigned int button, int pressed);
int oa_yui_wheel(int x, int y, int delta);
int oa_yui_key_event(unsigned int keycode, int pressed, unsigned int mods,
                     unsigned int ch);
int oa_yui_text_input(const char *text);
/* Poll and dispatch all pending xclient events; returns count dispatched. */
int oa_yui_pump_events(void);
/* Poll events, run update callbacks/game, render and present one frame. */
void oa_yui_tick(void);

/* Apply a YUI JSON update document to the live tree (see layer_update.h). */
int oa_yui_update_json(const char *json);
int oa_yui_set_root_offset(int x, int y);
typedef void (*oa_yui_pre_present_fn)(void *user);
void oa_yui_set_pre_present(oa_yui_pre_present_fn fn, void *user);
int oa_yui_draw_text_centered(const char *font_path, int font_size,
                              const char *text, int cx, int cy,
                              unsigned int rgb);

/* Theme files (upstream theme_manager API). */
int oa_yui_load_theme(const char *path);
int oa_yui_set_theme(const char *name);
const char *oa_yui_theme_name(void);
int oa_yui_read_theme_mode(const char *config_path, char *out, unsigned long cap);

/* Read root "size": [w, h] from a JSON UI file (window startup size). */
int oa_yui_read_json_size(const char *json_path, int *width, int *height);

/* Render one full frame to the framebuffer / display / xclient window and
 * present or flush it to the active backend. */
void oa_yui_render(void);
/* Render only layers marked dirty (for interactive event loops) and present. */
void oa_yui_render_dirty(void);

/* Dispatch pointer down/up at surface coordinates; returns non-zero when the
 * UI tree consumed the click. */
int oa_yui_tap(int x, int y);

/* Attach a click callback to a layer id (from JSON "id"). */
int oa_yui_on_click(const char *id, oa_yui_click_fn fn, void *user);

/* Layout query helpers used by tests/apps. */
int oa_yui_layer_rect(const char *id, int *x, int *y, int *w, int *h);
uint32_t oa_yui_checksum(void);

/* Live tree access (upstream Layer*; include layer.h for fields). */
struct Layer *oa_yui_root(void);
struct Layer *oa_yui_find_layer(const char *id);

/* Export the current framebuffer as a binary PPM (P6). */
int oa_yui_screenshot_ppm(oa_yui_write_fn write, void *ctx);
/* Save a PNG screenshot to a guest VFS path (upstream screenshot.c +
 * stb_image_write). */
int oa_yui_screenshot_png(const char *path);
uint32_t oa_yui_pixel(int x, int y);
unsigned long oa_yui_count_color(uint32_t rgb);

void oa_yui_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* OA_YUI_PORT_H */
