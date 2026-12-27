/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Internal backend configuration/screenshot hooks for the third-party YUI
 * OS-Anything port.
 */

#ifndef OA_YUI_BACKEND_H
#define OA_YUI_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#include "yui_port.h"

struct Layer;

int oa_yui_backend_set_memory(void *pixels, int width, int height,
                              int stride_pixels);
int oa_yui_backend_open_display(const char *name);
int oa_yui_backend_open_xclient(int width, int height, const char *title);
void oa_yui_backend_close(void);
int oa_yui_backend_set_fullscreen(int fullscreen);
int oa_yui_backend_mode(void);
int oa_yui_backend_poll_event(oa_yui_input_event_t *out);
int oa_yui_backend_dispatch_event(struct Layer *root,
                                  const oa_yui_input_event_t *event);
int oa_yui_backend_poll_and_dispatch(struct Layer *root);
uint32_t oa_yui_backend_checksum(void);
uint32_t oa_yui_backend_pixel(int x, int y);
unsigned long oa_yui_backend_count_color(uint32_t rgb);
int oa_yui_backend_screenshot_ppm(oa_yui_write_fn write, void *ctx);

#endif /* OA_YUI_BACKEND_H */
