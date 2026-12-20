/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * ewokos-desktop port for OS-Anything user processes.
 *
 * The upstream repository ships the Desk Protocol v1.0/v1.1 headers and C
 * reference helpers (libs/protocol), libdui's SDF drawing/theme layer and the
 * EwokOS-specific deskd/libdesk/vdevice stack.  This port exposes the
 * portable protocol + libdui pieces with an OS-Anything rendering backend:
 * an in-memory XRGB8888 surface or a mapped 32bpp display.v1 framebuffer.
 */

#ifndef OA_DESK_PORT_H
#define OA_DESK_PORT_H

#include <stddef.h>
#include <stdint.h>

#include "display.h"
#include "desk/desk.h"
#include "dui/dui_draw.h"
#include "dui/theme.h"
#include "gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OA_DESKTOP_DEMO_WIDTH 480U
#define OA_DESKTOP_DEMO_HEIGHT 270U

typedef struct oa_desktop_display {
    gfx_t gfx;
    uint32_t *mem_fb;
    unsigned int width;
    unsigned int height;
    unsigned int mem_pixels;
    unsigned int flushes;
    int hardware;
    int dev;
    int last_error;
    display_info_t info;
    unsigned char *fb;
    unsigned long fb_size;
} oa_desktop_display_t;

typedef int (*oa_desktop_write_fn)(const void *data, unsigned long len,
                                   void *ctx);

/* Load the compiled-in libdui theme defaults and initialize the fallback
 * font layer.  Safe to call repeatedly. */
int oa_desktop_port_init(void);

/* Render into a caller-owned XRGB8888 pixel buffer (stride = width). */
int oa_desktop_mem_display_create(oa_desktop_display_t *out,
                                  unsigned int width, unsigned int height,
                                  uint32_t *framebuffer, unsigned int pixels);
void oa_desktop_mem_display_destroy(oa_desktop_display_t *d);

/* Open and map a 32bpp display.v1 device.  Returns -ENOSYS / backend error
 * when no display service is available so apps can fall back to memory. */
int oa_desktop_display_create(oa_desktop_display_t *out, const char *name);
void oa_desktop_display_destroy(oa_desktop_display_t *d);

/* Flush a hardware display (memory displays only account the refresh). */
int oa_desktop_refresh(oa_desktop_display_t *d);

/* Draw the EwokOS desktop shell demo (wallpaper, MenuBar, window chrome with
 * live libdui theme tokens, Dock) into the active surface. */
int oa_desktop_render_demo(oa_desktop_display_t *d);

uint32_t oa_desktop_checksum(const void *data, size_t len);

/* Export the current surface as binary PPM (P6), like the xserver/YUI
 * screenshots used by the microkernel profiles. */
int oa_desktop_screenshot_ppm(const oa_desktop_display_t *d,
                              oa_desktop_write_fn write, void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* OA_DESK_PORT_H */
