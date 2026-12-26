/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * Internal low-level GPU driver ops adapter.  Drivers that do not implement
 * gpu-low.v1 leave oa_gpu_ops_t.low as NULL.
 */

#ifndef OA_GPU_LOW_OPS_H
#define OA_GPU_LOW_OPS_H

#include "gpu_low.h"

typedef struct oa_gpu_low_ops {
    int (*caps)(int instance, gpu_low_caps_t *out);
    int (*bo_import)(int instance, const gpu_bo_desc_t *desc,
                     gpu_bo_handle_t *out);
    int (*bo_destroy)(int instance, gpu_bo_handle_t bo);
    int (*bo_gpuva)(int instance, gpu_bo_handle_t bo,
                    unsigned long long *gpu_va);
    int (*submit)(int instance, const gpu_job_t *job,
                  gpu_fence_t *out_fence);
    int (*fence_poll)(int instance, gpu_fence_t fence);
    int (*fence_wait)(int instance, gpu_fence_t fence,
                      unsigned int timeout_ms);
    int (*fence_destroy)(int instance, gpu_fence_t fence);
    int (*status)(int instance, gpu_low_status_t *out);
} oa_gpu_low_ops_t;

#endif /* OA_GPU_LOW_OPS_H */
