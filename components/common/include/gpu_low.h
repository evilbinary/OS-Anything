/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu-low.v1 public handle ABI: vendor-neutral low-level GPU access for 3D /
 * compute stacks (BO import, opaque command submission and fences).  It is
 * optional and separate from the high-level composition API in gpu.h.
 *
 * Device handles come from gpu_open(); BO and fence handles are local to the
 * opening process / GPU service.  Command buffers live in imported BOs; their
 * encoding is defined by the vendor driver / user-mode driver pair.
 */

#ifndef OA_GPU_LOW_H
#define OA_GPU_LOW_H

#define GPU_LOW_ABI_VERSION 1U
#define GPU_LOW_MAX_BO 32U
#define GPU_LOW_MAX_FENCE 32U
#define GPU_LOW_MAX_CMD_BYTES (64U * 1024U)
#define GPU_LOW_MAX_BO_BYTES (256U * 1024U * 1024U)

#define GPU_BO_INVALID (-1)
#define GPU_FENCE_INVALID (-1)

/* gpu_low_caps_t.engines bits. */
#define GPU_LOW_ENGINE_RENDER (1U << 0)
#define GPU_LOW_ENGINE_COMPUTE (1U << 1)
#define GPU_LOW_ENGINE_TRANSFER (1U << 2)

/* gpu_bo_desc_t.flags bits. */
#define GPU_BO_FLAG_READ (1U << 0)
#define GPU_BO_FLAG_WRITE (1U << 1)
#define GPU_BO_FLAG_COHERENT (1U << 2)

typedef int gpu_bo_handle_t;
typedef int gpu_fence_t;

typedef struct gpu_bo_desc {
    unsigned long long phys; /* physical base, 4KiB aligned */
    unsigned int size;       /* bytes, 4KiB multiple */
    unsigned int flags;
} gpu_bo_desc_t;

typedef struct gpu_job {
    unsigned int engine; /* one GPU_LOW_ENGINE_* bit */
    unsigned int flags;  /* reserved, must be 0 */
    gpu_bo_handle_t cmd_bo;
    unsigned int cmd_offset; /* bytes, 4-byte aligned */
    unsigned int cmd_size;   /* bytes, 4-byte multiple */
    gpu_fence_t wait_fence;  /* GPU_FENCE_INVALID or prior fence */
} gpu_job_t;

typedef struct gpu_low_caps {
    unsigned int version;
    unsigned int engines;
    unsigned int flags;
    unsigned int max_bo_size;
    unsigned int max_bo_count;
    unsigned int va_bits;
} gpu_low_caps_t;

typedef struct gpu_low_status {
    unsigned int ready;
    unsigned int last_error;
    unsigned int fault_count;
    unsigned int reserved;
} gpu_low_status_t;

int gpu_low_caps(int dev, gpu_low_caps_t *out);
int gpu_low_bo_import(int dev, const gpu_bo_desc_t *desc,
                      gpu_bo_handle_t *out);
int gpu_low_bo_destroy(int dev, gpu_bo_handle_t bo);
int gpu_low_bo_gpuva(int dev, gpu_bo_handle_t bo,
                     unsigned long long *gpu_va);
int gpu_low_submit(int dev, const gpu_job_t *job, gpu_fence_t *out_fence);
int gpu_low_fence_poll(int dev, gpu_fence_t fence);
int gpu_low_fence_wait(int dev, gpu_fence_t fence, unsigned int timeout_ms);
int gpu_low_fence_destroy(int dev, gpu_fence_t fence);
int gpu_low_status(int dev, gpu_low_status_t *out);

#endif /* OA_GPU_LOW_H */
