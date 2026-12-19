/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_CAMERA_H
#define OA_CAMERA_H

#include <stddef.h>
#include <stdint.h>

#define CAMERA_WIDTH 320
#define CAMERA_HEIGHT 240
#define CAMERA_JPEG_MAX 49152U

typedef struct camera_status {
    int ready;
    int sensor_pid;
    int width;
    int height;
    size_t jpeg_size;
} camera_status_t;

int camera_ov2640_init(void);
int camera_ov2640_capture(void);
const uint8_t *camera_ov2640_framebuffer(size_t *out_len);
int camera_ov2640_set_colorbar(int enabled);
int camera_ov2640_status(camera_status_t *out);

#endif /* OA_CAMERA_H */
