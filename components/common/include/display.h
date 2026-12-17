/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * display.v1 public handle ABI.
 *
 * Opening a display returns a process-local handle.  display_info() reports
 * the firmware/hardware framebuffer geometry and native pixel format; fill
 * and flush operate on that framebuffer.
 */

#ifndef OA_DISPLAY_H
#define OA_DISPLAY_H

#define OA_DISPLAY_FMT_UNKNOWN 0U
#define OA_DISPLAY_FMT_RGB555 1U
#define OA_DISPLAY_FMT_RGB565 2U
#define OA_DISPLAY_FMT_BGR565 3U
#define OA_DISPLAY_FMT_ARGB8888 4U
#define OA_DISPLAY_FMT_RGB888 5U
#define OA_DISPLAY_FMT_NV12 6U

typedef struct display_info {
    unsigned int width;
    unsigned int height;
    unsigned int bpp;
    unsigned int pitch;
    unsigned int format;
    unsigned int fb_phys;
    unsigned int fb_size;
} display_info_t;

int display_open(const char *name);
int display_close(int dev);
int display_info(int dev, display_info_t *out);
int display_set_mode(int dev, unsigned int width, unsigned int height,
                     unsigned int bpp);
int display_fill(int dev, unsigned int rgb888);
int display_flush(int dev);

#endif /* OA_DISPLAY_H */
