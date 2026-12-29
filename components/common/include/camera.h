/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * camera.v1 public ABI for raw camera sensors.
 */

#ifndef OA_CAMERA_H
#define OA_CAMERA_H

#define CAMERA_WIDTH 1280u
#define CAMERA_HEIGHT 720u
#define CAMERA_RAW10_STRIDE (CAMERA_WIDTH * 10u / 8u)
#define CAMERA_FRAME_BYTES (CAMERA_RAW10_STRIDE * CAMERA_HEIGHT)

#define CAMERA_PARAM_EXPOSURE_LINES 1u
#define CAMERA_PARAM_ANALOG_GAIN 2u
#define CAMERA_PARAM_TEST_PATTERN 3u

typedef struct camera_status {
    unsigned int ready;
    unsigned int sensor_ok;
    unsigned int capture_ok;
    unsigned int stage;
    unsigned int chip_id;
    unsigned int width;
    unsigned int height;
    unsigned int stride;
    unsigned int frame_bytes;
    unsigned int mean_y;
    unsigned int bayer_order;
    unsigned int frames;
    int error;
    char stage_name[40];
    char last_error[48];
} camera_status_t;

int camera_init(void);
int camera_get_status(camera_status_t *out);
int camera_set_streaming(unsigned int enable);
int camera_capture_raw10(unsigned char *dst, unsigned int cap);
int camera_set_param(unsigned int param, unsigned int value);

#endif /* OA_CAMERA_H */
