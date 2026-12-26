/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * Internal helper shared by libuser's gpu.v1 and gpu-low.v1 clients so the
 * low-level ABI can reuse the device handle returned by gpu_open().
 */

#ifndef OA_GPU_CLIENT_H
#define OA_GPU_CLIENT_H

#include "gpu_ops.h"

typedef struct gpu_client_binding {
    int binding;
    const oa_gpu_ops_t *ops;
    int instance;
    int endpoint;
    int remote_dev;
} gpu_client_binding_t;

int gpu_client_binding_get(int dev, gpu_client_binding_t *out);

#endif /* OA_GPU_CLIENT_H */
