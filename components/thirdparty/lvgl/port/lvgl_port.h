/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * LVGL 9.6.1 port for OS-Anything user processes.
 *
 * The port is backend-agnostic: the tick comes from libuser oa_clock_ms(),
 * rendering can target an in-memory XRGB8888 surface (for tests/screenshots)
 * or a display.v1 device through libuser display_* calls.  Screenshots are
 * encoded as uncompressed RGB PNG using only a caller-provided write callback.
 */

#ifndef OA_LVGL_PORT_H
#define OA_LVGL_PORT_H

#include <stddef.h>
#include <stdint.h>
#include "display.h"
#include "lvgl/lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct oa_lvgl_port_display {
    lv_display_t *display;
    unsigned int width;
    unsigned int height;
    unsigned int flushes;
    unsigned int mem_pixels;
    uint32_t *mem_fb;
    int hardware;
    int dev;
    int last_error;
    display_info_t info;
    unsigned char *fb;
    unsigned long fb_size;
} oa_lvgl_port_display_t;

typedef int (*oa_lvgl_write_fn)(const void *data, unsigned long len, void *ctx);

/* Initialize LVGL once and bind lv_tick to libuser oa_clock_ms(). */
int oa_lvgl_port_init(void);

uint32_t oa_lvgl_port_tick_ms(void);

/* Create a display rendering into caller-owned XRGB8888 pixels. */
int oa_lvgl_mem_display_create(oa_lvgl_port_display_t *out,
                               unsigned int width,
                               unsigned int height,
                               uint32_t *framebuffer,
                               unsigned int pixels,
                               uint8_t *render_buf,
                               size_t render_size);
void oa_lvgl_mem_display_destroy(oa_lvgl_port_display_t *d);

/* Create a display on a display.v1 device (maps the hardware framebuffer).
 * Returns -ENOSYS when the active libuser backend has no display service. */
int oa_lvgl_display_create(oa_lvgl_port_display_t *out,
                           const char *name,
                           uint8_t *render_buf,
                           size_t render_size);
void oa_lvgl_display_destroy(oa_lvgl_port_display_t *d);

/* Flush pending LVGL rendering immediately. */
int oa_lvgl_refresh(oa_lvgl_port_display_t *d);

uint32_t oa_lvgl_checksum(const void *data, size_t len);

/* Encode the current display as an 8-bit RGB PNG.  Memory displays use the
 * XRGB8888 framebuffer; hardware displays read their mapped framebuffer. */
int oa_lvgl_screenshot_png(const oa_lvgl_port_display_t *d,
                           oa_lvgl_write_fn write,
                           void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* OA_LVGL_PORT_H */
