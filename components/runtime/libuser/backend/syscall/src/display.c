/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * libuser display.v1 facade for backends without a display service.
 * Keep the public display_* symbols resolvable for portable UI libraries
 * (LVGL / YUI) linked into kernel-posix or unikernel user apps.
 */

#include "display.h"

#ifndef OA_DISPLAY_ENOSYS
#define OA_DISPLAY_ENOSYS (-95)
#define OA_DISPLAY_WEAK __attribute__((weak))
#endif

OA_DISPLAY_WEAK int display_open(const char *name) {
    (void)name;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_close(int dev) {
    (void)dev;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_info(int dev, display_info_t *out) {
    (void)dev;
    (void)out;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK void *display_map(int dev, unsigned long *size) {
    (void)dev;
    if (size) {
        *size = 0;
    }
    return 0;
}

OA_DISPLAY_WEAK int display_unmap(int dev) {
    (void)dev;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp) {
    (void)dev;
    (void)width;
    (void)height;
    (void)bpp;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_fill(int dev, unsigned int rgb888) {
    (void)dev;
    (void)rgb888;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_fill_rect(int dev, unsigned int x, unsigned int y,
                      unsigned int width, unsigned int height,
                      unsigned int rgb888) {
    (void)dev;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    (void)rgb888;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_flush(int dev) {
    (void)dev;
    return OA_DISPLAY_ENOSYS;
}

OA_DISPLAY_WEAK int display_flush_rect(int dev, unsigned int x, unsigned int y,
                       unsigned int width, unsigned int height) {
    (void)dev;
    (void)x;
    (void)y;
    (void)width;
    (void)height;
    return OA_DISPLAY_ENOSYS;
}
