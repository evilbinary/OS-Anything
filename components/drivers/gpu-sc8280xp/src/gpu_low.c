/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * SC8280XP / Adreno 690 low-level GPU backend for gpu_low_core.
 *
 * This file contains only hardware-specific pieces: capability values,
 * identity GPU VA binding through SMMU CB0, CP ring submission and CP fence
 * polling/waiting.  BO/fence/job state lives in gpu_low_core.
 */

#include "gpu_internal.h"

#include <string.h>

#define LOW_CP_MEM_WRITE 0x3du
#define LOW_TEST_SIZE 4096u
#define LOW_TEST_DST_OFF 256u
#define LOW_VA_BITS 36u
#define LOW_VA_LIMIT (1ull << LOW_VA_BITS)

static gpu_dma_buf_t g_low_test;

static int sc8280xp_low_caps(int instance, gpu_low_caps_t *out) {
    if (instance != 0 || !out) {
        return -22;
    }
    out->engines = GPU_LOW_ENGINE_RENDER | GPU_LOW_ENGINE_COMPUTE |
                   GPU_LOW_ENGINE_TRANSFER;
    out->flags = 0;
    out->max_bo_size = GPU_LOW_MAX_BO_BYTES;
    out->va_bits = LOW_VA_BITS;
    return 0;
}

static int sc8280xp_low_get_param(int instance, unsigned int param,
                                  unsigned long long *value) {
    if (instance != 0) {
        return -22;
    }
    return gpu_core_get_param(param, value);
}

static int sc8280xp_low_bo_import(int instance, const gpu_bo_desc_t *desc,
                                  unsigned long long *gpu_va) {
    if (instance != 0 || !desc || !gpu_va) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    if (desc->phys >= LOW_VA_LIMIT ||
        (unsigned long long)desc->size > LOW_VA_LIMIT - desc->phys) {
        return -22;
    }
    *gpu_va = desc->phys; /* SMMU CB0 identity map */
    return 0;
}

static int sc8280xp_low_ready(int instance) {
    return instance == 0 && gpu_core_comp_ready() ? 1 : 0;
}

static int sc8280xp_low_submit(int instance, unsigned int engine,
                               unsigned int flags,
                               const gpu_low_cmd_t *cmds, unsigned int count,
                               unsigned int wait_seq,
                               unsigned int *out_seq) {
    (void)flags;
    (void)wait_seq; /* single CP ring preserves submit order */
    if (instance != 0) {
        return -22;
    }
    if (!gpu_core_comp_ready()) {
        return -6;
    }
    if (!cmds || count == 0 || count > GPU_LOW_MAX_JOB_CMDS || !out_seq) {
        return -22;
    }
    gpu_ring_ib_t ring_ibs[GPU_LOW_MAX_JOB_CMDS];
    for (unsigned int i = 0; i < count; i++) {
        if (cmds[i].addr == 0 || (cmds[i].addr & 3ull) != 0 ||
            cmds[i].size == 0 || (cmds[i].size & 3u) != 0) {
            return -22;
        }
        uint32_t dwords = cmds[i].size / 4u;
        if (dwords == 0 || dwords > (1u << 19)) {
            return -22;
        }
        ring_ibs[i].pa = cmds[i].addr;
        ring_ibs[i].dwords = dwords;
    }
    uint32_t seq = 0;
    if (gpu_ring_submit_ibs(ring_ibs, count, &seq) != 0) {
        return -5;
    }
    *out_seq = seq;
    return 0;
}

static int sc8280xp_low_fence_poll(int instance, unsigned int seq) {
    if (instance != 0) {
        return -22;
    }
    return gpu_ring_poll_seq(seq);
}

static int sc8280xp_low_fence_wait(int instance, unsigned int seq,
                                   unsigned int timeout_ms) {
    if (instance != 0) {
        return -22;
    }
    return gpu_ring_wait_seq(seq, timeout_ms);
}

const oa_gpu_low_backend_t gpu_sc8280xp_low_backend = {
    .caps = sc8280xp_low_caps,
    .get_param = sc8280xp_low_get_param,
    .bo_import = sc8280xp_low_bo_import,
    .submit = sc8280xp_low_submit,
    .fence_poll = sc8280xp_low_fence_poll,
    .fence_wait = sc8280xp_low_fence_wait,
    .ready = sc8280xp_low_ready,
};

#ifndef OA_GPU_OPS_ONLY
int gpu_low_caps(int dev, gpu_low_caps_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 && out
               ? gpu_low_core_ops.device.caps(instance, out)
               : -22;
}

int gpu_low_bo_import(int dev, const gpu_bo_desc_t *desc,
                      gpu_bo_handle_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.memory.bo_import(instance, desc, out)
               : -22;
}

int gpu_low_bo_destroy(int dev, gpu_bo_handle_t bo) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.memory.bo_destroy(instance, bo)
               : -22;
}

int gpu_low_bo_gpuva(int dev, gpu_bo_handle_t bo,
                     unsigned long long *gpu_va) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.memory.bo_gpuva(instance, bo, gpu_va)
               : -22;
}

int gpu_low_fence_poll(int dev, gpu_fence_t fence) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.sync.fence_poll(instance, fence)
               : -22;
}

int gpu_low_fence_wait(int dev, gpu_fence_t fence,
                       unsigned int timeout_ms) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.sync.fence_wait(instance, fence,
                                                  timeout_ms)
               : -22;
}

int gpu_low_fence_destroy(int dev, gpu_fence_t fence) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.sync.fence_destroy(instance, fence)
               : -22;
}

int gpu_low_status(int dev, gpu_low_status_t *out) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0 && out
               ? gpu_low_core_ops.device.status(instance, out)
               : -22;
}

int gpu_low_get_param(int dev, unsigned int param,
                      unsigned long long *value) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.device.get_param(instance, param, value)
               : -22;
}

int gpu_low_bo_cpu_prep(int dev, gpu_bo_handle_t bo, unsigned int op,
                        unsigned int timeout_ms) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.memory.bo_cpu_prep(instance, bo, op,
                                                     timeout_ms)
               : -22;
}

int gpu_low_bo_cpu_finish(int dev, gpu_bo_handle_t bo, unsigned int op) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.memory.bo_cpu_finish(instance, bo, op)
               : -22;
}

int gpu_low_job_begin(int dev, unsigned int engine, unsigned int flags,
                      gpu_fence_t wait_fence, gpu_job_builder_t *out_job) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.submit.job_begin(instance, engine, flags,
                                                   wait_fence, out_job)
               : -22;
}

int gpu_low_job_add_cmd(int dev, gpu_job_builder_t job,
                        gpu_bo_handle_t cmd_bo, unsigned int cmd_offset,
                        unsigned int cmd_size) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.submit.job_add_cmd(instance, job, cmd_bo,
                                                     cmd_offset, cmd_size)
               : -22;
}

int gpu_low_job_add_bo(int dev, gpu_job_builder_t job, gpu_bo_handle_t bo,
                       unsigned int flags) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.submit.job_add_bo(instance, job, bo, flags)
               : -22;
}

int gpu_low_job_commit(int dev, gpu_job_builder_t job,
                       gpu_fence_t *out_fence) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.submit.job_commit(instance, job, out_fence)
               : -22;
}

int gpu_low_job_abort(int dev, gpu_job_builder_t job) {
    int instance = gpu_dev_instance(dev);
    return instance >= 0
               ? gpu_low_core_ops.submit.job_abort(instance, job)
               : -22;
}
#endif /* OA_GPU_OPS_ONLY */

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
    int rc = gpu_low_core_ops.memory.bo_import(0, &desc, &bo);
    unsigned long long gpu_va = 0;
    if (rc == 0) {
        rc = gpu_low_core_ops.memory.bo_gpuva(0, bo, &gpu_va);
    }
    if (rc == 0 && gpu_va != desc.phys) {
        rc = -22;
    }
    gpu_fence_t fence = GPU_FENCE_INVALID;
    if (rc == 0) {
        gpu_job_builder_t job = GPU_JOB_INVALID;
        rc = gpu_low_core_ops.submit.job_begin(0, GPU_LOW_ENGINE_TRANSFER, 0,
                                               GPU_FENCE_INVALID, &job);
        if (rc == 0) {
            rc = gpu_low_core_ops.submit.job_add_cmd(0, job, bo, 0,
                                                     n * 4u);
        }
        if (rc == 0) {
            rc = gpu_low_core_ops.submit.job_commit(0, job, &fence);
        }
    }
    int poll = 0;
    if (rc == 0) {
        rc = gpu_low_core_ops.sync.fence_wait(0, fence, 1000u);
        if (rc == 0) {
            poll = gpu_low_core_ops.sync.fence_poll(0, fence);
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
        (void)gpu_low_core_ops.sync.fence_destroy(0, fence);
    }
    if (bo != GPU_BO_INVALID) {
        (void)gpu_low_core_ops.memory.bo_destroy(0, bo);
    }
    return ok ? 0 : -1;
}
