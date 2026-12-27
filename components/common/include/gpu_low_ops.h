/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * Internal low-level GPU ops adapter, split by responsibility:
 *   device  - capability / parameter / status queries
 *   memory  - BO import, lifetime, GPU VA and CPU access synchronization
 *   submit  - job builder and submission
 *   sync    - fence query / wait / destroy
 * gpu_low_core_ops implements this table; drivers implement the smaller
 * oa_gpu_low_backend_t in gpu_low_backend.h.
 */

#ifndef OA_GPU_LOW_OPS_H
#define OA_GPU_LOW_OPS_H

#include "gpu_low.h"

typedef struct oa_gpu_low_device_ops {
    int (*caps)(int instance, gpu_low_caps_t *out);
    int (*get_param)(int instance, unsigned int param,
                     unsigned long long *value);
    int (*status)(int instance, gpu_low_status_t *out);
} oa_gpu_low_device_ops_t;

typedef struct oa_gpu_low_memory_ops {
    int (*bo_import)(int instance, const gpu_bo_desc_t *desc,
                     gpu_bo_handle_t *out);
    int (*bo_destroy)(int instance, gpu_bo_handle_t bo);
    int (*bo_gpuva)(int instance, gpu_bo_handle_t bo,
                    unsigned long long *gpu_va);
    int (*bo_cpu_prep)(int instance, gpu_bo_handle_t bo, unsigned int op,
                       unsigned int timeout_ms);
    int (*bo_cpu_finish)(int instance, gpu_bo_handle_t bo, unsigned int op);
} oa_gpu_low_memory_ops_t;

typedef struct oa_gpu_low_submit_ops {
    int (*job_begin)(int instance, unsigned int engine, unsigned int flags,
                     gpu_fence_t wait_fence, gpu_job_builder_t *out_job);
    int (*job_add_cmd)(int instance, gpu_job_builder_t job,
                       gpu_bo_handle_t cmd_bo, unsigned int cmd_offset,
                       unsigned int cmd_size);
    int (*job_add_bo)(int instance, gpu_job_builder_t job,
                      gpu_bo_handle_t bo, unsigned int flags);
    int (*job_commit)(int instance, gpu_job_builder_t job,
                      gpu_fence_t *out_fence);
    int (*job_abort)(int instance, gpu_job_builder_t job);
} oa_gpu_low_submit_ops_t;

typedef struct oa_gpu_low_sync_ops {
    int (*fence_poll)(int instance, gpu_fence_t fence);
    int (*fence_wait)(int instance, gpu_fence_t fence,
                      unsigned int timeout_ms);
    int (*fence_destroy)(int instance, gpu_fence_t fence);
} oa_gpu_low_sync_ops_t;

typedef struct oa_gpu_low_ops {
    oa_gpu_low_device_ops_t device;
    oa_gpu_low_memory_ops_t memory;
    oa_gpu_low_submit_ops_t submit;
    oa_gpu_low_sync_ops_t sync;
} oa_gpu_low_ops_t;

#endif /* OA_GPU_LOW_OPS_H */
