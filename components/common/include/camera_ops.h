/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_CAMERA_OPS_H
#define OA_CAMERA_OPS_H

#include "camera.h"

typedef struct oa_camera_ops {
    int (*init)(void);
    int (*get_status)(camera_status_t *out);
    int (*set_streaming)(unsigned int enable);
    int (*capture_raw10)(unsigned char *dst, unsigned int cap);
    int (*set_param)(unsigned int param, unsigned int value);
} oa_camera_ops_t;

#endif /* OA_CAMERA_OPS_H */
