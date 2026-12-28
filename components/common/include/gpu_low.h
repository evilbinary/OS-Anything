/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu-low.v1 public handle ABI: vendor-neutral low-level GPU access for 3D /
 * compute stacks (BO import, command buffer submission and fences).  It is
 * optional and separate from the high-level composition API in gpu.h.
 *
 * Device handles come from gpu_open(); BO and fence handles are local to the
 * opening process / GPU service.  Command buffers live in imported BOs; their
 * encoding is defined by the vendor driver / user-mode driver pair.
 */

#ifndef OA_GPU_LOW_H
#define OA_GPU_LOW_H

#define GPU_LOW_ABI_VERSION 2U
#define GPU_LOW_MAX_BO 256U
#define GPU_LOW_MAX_FENCE 256U
#define GPU_LOW_MAX_CMD_BYTES (1024U * 1024U)
#define GPU_LOW_MAX_BO_BYTES (256U * 1024U * 1024U)
#define GPU_LOW_MAX_JOB_CMDS 16U
#define GPU_LOW_MAX_JOB_BOS 64U

#define GPU_BO_INVALID (-1)
#define GPU_FENCE_INVALID (-1)
#define GPU_JOB_INVALID (-1)

/* gpu_low_caps_t.engines bits. */
#define GPU_LOW_ENGINE_RENDER (1U << 0)
#define GPU_LOW_ENGINE_COMPUTE (1U << 1)
#define GPU_LOW_ENGINE_TRANSFER (1U << 2)

/* gpu_bo_desc_t.flags bits. */
#define GPU_BO_FLAG_READ (1U << 0)
#define GPU_BO_FLAG_WRITE (1U << 1)
#define GPU_BO_FLAG_COHERENT (1U << 2)
#define GPU_BO_FLAG_SCANOUT (1U << 3)
#define GPU_BO_FLAG_GPU_READONLY (1U << 4)
#define GPU_BO_FLAG_COMMAND (1U << 5)
#define GPU_BO_FLAG_IMAGE (1U << 6)
#define GPU_BO_FLAG_MASK                                  \
    (GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE |               \
     GPU_BO_FLAG_COHERENT | GPU_BO_FLAG_SCANOUT |         \
     GPU_BO_FLAG_GPU_READONLY | GPU_BO_FLAG_COMMAND |     \
     GPU_BO_FLAG_IMAGE)

/* gpu_low_bo_cpu_prep/finish op bits (aligned with Mesa BO prep ops). */
#define GPU_BO_PREP_READ (1U << 0)
#define GPU_BO_PREP_WRITE (1U << 1)
#define GPU_BO_PREP_NOSYNC (1U << 2)
#define GPU_BO_PREP_FLUSH (1U << 3)
#define GPU_BO_PREP_MASK                                  \
    (GPU_BO_PREP_READ | GPU_BO_PREP_WRITE | GPU_BO_PREP_NOSYNC | \
     GPU_BO_PREP_FLUSH)

/* gpu_low_get_param ids (vendor-neutral; adapters map driver UAPI params). */
#define GPU_LOW_PARAM_CHIP_ID 0U
#define GPU_LOW_PARAM_GPU_ID 1U
#define GPU_LOW_PARAM_GMEM_SIZE 2U
#define GPU_LOW_PARAM_GMEM_BASE 3U
#define GPU_LOW_PARAM_MAX_FREQ 4U
#define GPU_LOW_PARAM_TIMESTAMP 5U
#define GPU_LOW_PARAM_NR_PRIORITIES 6U
#define GPU_LOW_PARAM_FAULTS 7U
#define GPU_LOW_PARAM_SUSPENDS 8U
#define GPU_LOW_PARAM_VA_SIZE 9U
#define GPU_LOW_PARAM_DEBUG_BASE 0x100U

typedef int gpu_bo_handle_t;
typedef int gpu_fence_t;
typedef int gpu_job_builder_t;

typedef struct gpu_bo_desc {
    unsigned long long phys; /* physical base, 4KiB aligned */
    unsigned int size;       /* bytes, 4KiB multiple */
    unsigned int flags;
} gpu_bo_desc_t;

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
int gpu_low_fence_poll(int dev, gpu_fence_t fence);
int gpu_low_fence_wait(int dev, gpu_fence_t fence, unsigned int timeout_ms);
int gpu_low_fence_destroy(int dev, gpu_fence_t fence);
int gpu_low_status(int dev, gpu_low_status_t *out);
int gpu_low_get_param(int dev, unsigned int param,
                      unsigned long long *value);
int gpu_low_bo_cpu_prep(int dev, gpu_bo_handle_t bo, unsigned int op,
                        unsigned int timeout_ms);
int gpu_low_bo_cpu_finish(int dev, gpu_bo_handle_t bo, unsigned int op);
int gpu_low_job_begin(int dev, unsigned int engine, unsigned int flags,
                      gpu_fence_t wait_fence, gpu_job_builder_t *out_job);
int gpu_low_job_add_cmd(int dev, gpu_job_builder_t job,
                        gpu_bo_handle_t cmd_bo, unsigned int cmd_offset,
                        unsigned int cmd_size);
int gpu_low_job_add_bo(int dev, gpu_job_builder_t job, gpu_bo_handle_t bo,
                       unsigned int flags);
int gpu_low_job_commit(int dev, gpu_job_builder_t job,
                       gpu_fence_t *out_fence);
int gpu_low_job_abort(int dev, gpu_job_builder_t job);

/* Convenience helper for the common single-command case.  It is built on
 * top of the job builder in the client library and is not a service/IPC op. */
static inline int gpu_low_submit_one(int dev, unsigned int engine,
                                     gpu_bo_handle_t cmd_bo,
                                     unsigned int cmd_offset,
                                     unsigned int cmd_size,
                                     gpu_fence_t wait_fence,
                                     gpu_fence_t *out_fence) {
    gpu_job_builder_t job = GPU_JOB_INVALID;
    int rc = gpu_low_job_begin(dev, engine, 0, wait_fence, &job);
    if (rc == 0) {
        rc = gpu_low_job_add_cmd(dev, job, cmd_bo, cmd_offset, cmd_size);
    }
    if (rc != 0) {
        if (job != GPU_JOB_INVALID) {
            (void)gpu_low_job_abort(dev, job);
        }
        return rc;
    }
    return gpu_low_job_commit(dev, job, out_fence);
}

#endif /* OA_GPU_LOW_H */
