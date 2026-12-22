/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-23
 *
 * XClient window framebuffer PNG screenshot encoder.
 */

#ifndef OA_XSCREENSHOT_H
#define OA_XSCREENSHOT_H

#define XSCREENSHOT_MAX_WIDTH 4096U

/* Upright XRGB8888/ARGB8888 window buffer.  stride is in bytes. */
typedef struct {
    const unsigned int *pixels;
    unsigned int width;
    unsigned int height;
    unsigned int stride;
} xscreenshot_image_t;

/* Writes an uncompressed 8-bit RGB PNG of the source rectangle to path.
 * width/height == 0 captures the full image; out-of-bounds parts are clipped.
 * On success out_w and out_h receive the encoded size and the total bytes
 * written is returned; negative error code on failure. */
long xscreenshot_save_png(const char *path,
                          const xscreenshot_image_t *image,
                          unsigned int x, unsigned int y,
                          unsigned int width, unsigned int height,
                          unsigned int *out_w, unsigned int *out_h);

#endif /* OA_XSCREENSHOT_H */
