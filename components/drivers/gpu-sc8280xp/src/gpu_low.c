/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * SC8280XP / Adreno 690 low-level GPU interface (gpu-low.v1).
 *
 * Imports physical BOs into a small handle table, returns the GPU VA
 * (identity-mapped CB0 for now) and submits an opaque command buffer as a
 * CP indirect buffer.  Submission waits for a CP fence, so returned fences
 * are already complete; the fence table still exposes the generic
 * poll/wait/destroy contract for clients and future async backends.
 */

#include "gpu_internal.h"

#include <string.h>

#define LOW_CP_MEM_WRITE 0x3du
#define LOW_TEST_SIZE 4096u
#define LOW_TEST_DST_OFF 256u

typedef struct {
    bool used;
    uint64_t phys;
    uint32_t size;
    uint32_t flags;
} low_bo_t;

typedef struct {
    bool used;
    bool done;
} low_fence_t;

static low_bo_t g_low_bos[GPU_LOW_MAX_BO];
static low_fence_t g_low_fences[GPU_LOW_MAX_FENCE];
static gpu_dma_buf_t g_low_test;
static uint32_t g_low_last_error;
static uint32_t g_low_fault_count;

static int low_caps(int instance, gpu_low_caps_t *out) {
    if (instance != 0 || !out) {
        return -22;
    }
    out->version = GPU_LOW_ABI_VERSION;
    out->engines = GPU_LOW_ENGINE_RENDER | GPU_LOW_ENGINE_COMPUTE |
                   GPU_LOW_ENGINE_TRANSFER;
    out->flags = 0;
    out->max_bo_size = GPU_LOW_MAX_BO_BYTES;
    out->max_bo_count = GPU_LOW_MAX_BO;
    out->va_bits = 36; /* SMMU CB0 identity map covers [0, 64GB) */
    return 0;
}

static int low_bo_import(int instance, const gpu_bo_desc_t *desc,
                         gpu_bo_handle_t *out) {
    if (instance != 0 || !desc || !out) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    if (desc->phys == 0 || (desc->phys & 4095ull) != 0 || desc->size == 0 ||
        (desc->size & 4095u) != 0 || desc->size > GPU_LOW_MAX_BO_BYTES) {
        return -22;
    }
    if (desc->flags & ~(GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE |
                        GPU_BO_FLAG_COHERENT)) {
        return -22;
    }
    if (desc->phys >= (1ull << 36) ||
        (uint64_t)desc->size > (1ull << 36) - desc->phys) {
        return -22;
    }
    for (int i = 0; i < (int)GPU_LOW_MAX_BO; i++) {
        if (!g_low_bos[i].used) {
            g_low_bos[i].used = true;
            g_low_bos[i].phys = desc->phys;
            g_low_bos[i].size = desc->size;
            g_low_bos[i].flags = desc->flags;
            *out = i;
            return 0;
        }
    }
    return -12;
}

static int low_bo_destroy(int instance, gpu_bo_handle_t bo) {
    if (instance != 0 || bo < 0 || bo >= (int)GPU_LOW_MAX_BO) {
        return -22;
    }
    if (!g_low_bos[bo].used) {
        return -22;
    }
    memset(&g_low_bos[bo], 0, sizeof(g_low_bos[bo]));
    return 0;
}

static int low_bo_gpuva(int instance, gpu_bo_handle_t bo,
                        unsigned long long *gpu_va) {
    if (instance != 0 || !gpu_va || bo < 0 || bo >= (int)GPU_LOW_MAX_BO) {
        return -22;
    }
    if (!g_low_bos[bo].used) {
        return -22;
    }
    *gpu_va = (unsigned long long)g_low_bos[bo].phys;
    return 0;
}

static int low_submit(int instance, const gpu_job_t *job,
                      gpu_fence_t *out_fence) {
    if (instance != 0 || !job || !out_fence) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    if (job->engine == 0 ||
        (job->engine & ~(GPU_LOW_ENGINE_RENDER | GPU_LOW_ENGINE_COMPUTE |
                         GPU_LOW_ENGINE_TRANSFER)) != 0 ||
        (job->engine & (job->engine - 1u)) != 0 || job->flags != 0) {
        return -22;
    }
    if (job->cmd_bo < 0 || job->cmd_bo >= (int)GPU_LOW_MAX_BO ||
        !g_low_bos[job->cmd_bo].used) {
        return -22;
    }
    if (job->cmd_size == 0 || (job->cmd_size & 3u) != 0 ||
        (job->cmd_offset & 3u) != 0 ||
        job->cmd_size > GPU_LOW_MAX_CMD_BYTES ||
        (uint64_t)job->cmd_offset + job->cmd_size >
            g_low_bos[job->cmd_bo].size) {
        return -22;
    }
    if (job->wait_fence != GPU_FENCE_INVALID) {
        if (job->wait_fence < 0 ||
            job->wait_fence >= (int)GPU_LOW_MAX_FENCE ||
            !g_low_fences[job->wait_fence].used) {
            return -22;
        }
        if (!g_low_fences[job->wait_fence].done) {
            return -11;
        }
    }
    int fence_slot = -1;
    for (int i = 0; i < (int)GPU_LOW_MAX_FENCE; i++) {
        if (!g_low_fences[i].used) {
            fence_slot = i;
            break;
        }
    }
    if (fence_slot < 0) {
        return -12;
    }
    uint64_t cmd_pa = g_low_bos[job->cmd_bo].phys + job->cmd_offset;
    if (gpu_submit_ib_phys(cmd_pa, job->cmd_size / 4u) != 0) {
        g_low_last_error = 1;
        g_low_fault_count++;
        return -5;
    }
    g_low_fences[fence_slot].used = true;
    g_low_fences[fence_slot].done = true;
    g_low_last_error = 0;
    *out_fence = fence_slot;
    return 0;
}

static int low_fence_poll(int instance, gpu_fence_t fence) {
    if (instance != 0 || fence < 0 || fence >= (int)GPU_LOW_MAX_FENCE) {
        return -22;
    }
    if (!g_low_fences[fence].used) {
        return -22;
    }
    return g_low_fences[fence].done ? 1 : 0;
}

static int low_fence_wait(int instance, gpu_fence_t fence,
                          unsigned int timeout_ms) {
    (void)timeout_ms;
    int rc = low_fence_poll(instance, fence);
    if (rc < 0) {
        return rc;
    }
    return rc ? 0 : -11;
}

static int low_fence_destroy(int instance, gpu_fence_t fence) {
    if (instance != 0 || fence < 0 || fence >= (int)GPU_LOW_MAX_FENCE) {
        return -22;
    }
    if (!g_low_fences[fence].used) {
        return -22;
    }
    memset(&g_low_fences[fence], 0, sizeof(g_low_fences[fence]));
    return 0;
}

static int low_status(int instance, gpu_low_status_t *out) {
    if (instance != 0 || !out) {
        return -22;
    }
    out->ready = gpu_core_comp_ready() ? 1u : 0u;
    out->last_error = g_low_last_error;
    out->fault_count = g_low_fault_count;
    out->reserved = 0;
    return 0;
}

const oa_gpu_low_ops_t gpu_sc8280xp_low_ops = {
    .caps = low_caps,
    .bo_import = low_bo_import,
    .bo_destroy = low_bo_destroy,
    .bo_gpuva = low_bo_gpuva,
    .submit = low_submit,
    .fence_poll = low_fence_poll,
    .fence_wait = low_fence_wait,
    .fence_destroy = low_fence_destroy,
    .status = low_status,
};

int gpu_low_selftest(void) {
    if (!g_low_test.va &&
        gpu_dma_alloc(&g_low_test, LOW_TEST_SIZE, "low-test") != 0) {
        return -1;
    }
    memset(g_low_test.va, 0, g_low_test.size);
    uint64_t dst = g_low_test.pa + LOW_TEST_DST_OFF;
    uint32_t *cmd = (uint32_t *)g_low_test.va;
    uint32_t n = 0;
    static const uint32_t magic[4] = {
        0x13579bdfu, 0x2468ace0u, 0x0badc0deu, 0xfeedfaceu,
    };
    cmd[n++] = gpu_pm4_pkt7(LOW_CP_MEM_WRITE, 6);
    cmd[n++] = (uint32_t)dst;
    cmd[n++] = (uint32_t)(dst >> 32);
    for (uint32_t i = 0; i < 4u; i++) {
        cmd[n++] = magic[i];
    }
    gpu_dmb();

    gpu_bo_desc_t desc = {
        .phys = g_low_test.pa,
        .size = LOW_TEST_SIZE,
        .flags = GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE,
    };
    gpu_bo_handle_t bo = GPU_BO_INVALID;
    int rc = low_bo_import(0, &desc, &bo);
    unsigned long long gpu_va = 0;
    if (rc == 0) {
        rc = low_bo_gpuva(0, bo, &gpu_va);
    }
    if (rc == 0 && gpu_va != desc.phys) {
        rc = -22;
    }
    gpu_fence_t fence = GPU_FENCE_INVALID;
    if (rc == 0) {
        gpu_job_t job = {
            .engine = GPU_LOW_ENGINE_TRANSFER,
            .flags = 0,
            .cmd_bo = bo,
            .cmd_offset = 0,
            .cmd_size = n * 4u,
            .wait_fence = GPU_FENCE_INVALID,
        };
        rc = low_submit(0, &job, &fence);
    }
    int poll = 0;
    if (rc == 0) {
        rc = low_fence_wait(0, fence, 1000u);
        if (rc == 0) {
            poll = low_fence_poll(0, fence);
        }
    }
    volatile uint32_t *mem =
        (volatile uint32_t *)(g_low_test.va + LOW_TEST_DST_OFF);
    bool ok = rc == 0 && poll == 1 && mem[0] == magic[0] &&
              mem[1] == magic[1] && mem[2] == magic[2] &&
              mem[3] == magic[3];
    gpu_log("low selftest %s bo=%d fence=%d gpuva=0x%llx "
            "magic=%08x/%08x/%08x/%08x\n",
            ok ? "ok" : "failed", bo, fence, gpu_va, mem[0], mem[1], mem[2],
            mem[3]);
    if (fence != GPU_FENCE_INVALID) {
        (void)low_fence_destroy(0, fence);
    }
    if (bo != GPU_BO_INVALID) {
        (void)low_bo_destroy(0, bo);
    }
    return ok ? 0 : -1;
}

#ifndef OA_GPU_OPS_ONLY
int gpu_low_caps(int dev, gpu_low_caps_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 ? gpu_sc8280xp_low_ops.caps(instance, out) : -22;
}

int gpu_low_bo_import(int dev, const gpu_bo_desc_t *desc,
                      gpu_bo_handle_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_low_ops.bo_import(instance, desc, out)
               : -22;
}

int gpu_low_bo_destroy(int dev, gpu_bo_handle_t bo) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 ? gpu_sc8280xp_low_ops.bo_destroy(instance, bo)
                         : -22;
}

int gpu_low_bo_gpuva(int dev, gpu_bo_handle_t bo,
                     unsigned long long *gpu_va) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_low_ops.bo_gpuva(instance, bo, gpu_va)
               : -22;
}

int gpu_low_submit(int dev, const gpu_job_t *job, gpu_fence_t *out_fence) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_low_ops.submit(instance, job, out_fence)
               : -22;
}

int gpu_low_fence_poll(int dev, gpu_fence_t fence) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_low_ops.fence_poll(instance, fence)
               : -22;
}

int gpu_low_fence_wait(int dev, gpu_fence_t fence, unsigned int timeout_ms) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_low_ops.fence_wait(instance, fence, timeout_ms)
               : -22;
}

int gpu_low_fence_destroy(int dev, gpu_fence_t fence) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_sc8280xp_low_ops.fence_destroy(instance, fence)
               : -22;
}

int gpu_low_status(int dev, gpu_low_status_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 ? gpu_sc8280xp_low_ops.status(instance, out)
                         : -22;
}
#endif /* OA_GPU_OPS_ONLY */
