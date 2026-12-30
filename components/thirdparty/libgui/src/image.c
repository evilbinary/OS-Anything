/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "image.h"

#include <stdlib.h>
#include <string.h>

void *bitmap_create(i32 w, i32 h, u32 bitperpixel, u32 color) {
    if (w <= 0 || h <= 0 || (bitperpixel != 16 && bitperpixel != 32)) {
        return NULL;
    }
    bitmap_t *bitmap = (bitmap_t *)calloc(1, sizeof(bitmap_t));
    if (!bitmap) {
        return NULL;
    }
    u32 pixels = (u32)w * (u32)h;
    bitmap->bits = calloc(pixels, bitperpixel >> 3);
    if (!bitmap->bits) {
        free(bitmap);
        return NULL;
    }
    bitmap->w = w;
    bitmap->h = h;
    bitmap->length = (i32)pixels;
    bitmap->bitperpixel = (i32)bitperpixel;
    if (color != 0) {
        if (bitperpixel == 16) {
            u16 *p = (u16 *)bitmap->bits;
            for (u32 i = 0; i < pixels; i++) {
                p[i] = (u16)color;
            }
        } else {
            u32 *p = (u32 *)bitmap->bits;
            for (u32 i = 0; i < pixels; i++) {
                p[i] = color;
            }
        }
    }
    return bitmap;
}
