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

typedef int (*oa_yui_write_fn)(const void *data, unsigned long len, void *ctx);

int oa_yui_backend_set_memory(void *pixels, int width, int height,
                              int stride_pixels);
int oa_yui_backend_open_display(const char *name);
void oa_yui_backend_close(void);
uint32_t oa_yui_backend_checksum(void);
int oa_yui_backend_screenshot_ppm(oa_yui_write_fn write, void *ctx);

#endif /* OA_YUI_BACKEND_H */
