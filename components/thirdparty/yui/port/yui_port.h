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

/* Initialize YUI, parse JSON UI description, lay out against the memory
 * framebuffer (XRGB8888, stride = width pixels) and prepare rendering. */
int oa_yui_init(const char *json, int width, int height, void *framebuffer,
                unsigned long framebuffer_bytes);

/* Same as oa_yui_init, but renders directly to a 32bpp display.v1 device.
 * Returns a negative error (e.g. -ENOSYS) when no usable display exists. */
int oa_yui_init_display(const char *json, const char *display_name);

/* Render one full frame to the framebuffer / display and flush if needed. */
void oa_yui_render(void);

/* Dispatch pointer down/up at surface coordinates; returns non-zero when the
 * UI tree consumed the click. */
int oa_yui_tap(int x, int y);

/* Attach a click callback to a layer id (from JSON "id"). */
int oa_yui_on_click(const char *id, oa_yui_click_fn fn, void *user);

/* Layout query helpers used by tests/apps. */
int oa_yui_layer_rect(const char *id, int *x, int *y, int *w, int *h);
uint32_t oa_yui_checksum(void);

/* Export the current framebuffer as a binary PPM (P6). */
int oa_yui_screenshot_ppm(oa_yui_write_fn write, void *ctx);

void oa_yui_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* OA_YUI_PORT_H */
