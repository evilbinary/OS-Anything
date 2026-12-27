/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Generic gpu-low state manager: BO/fence/job-builder handles, validation
 * and dependency tracking.  Hardware backends implement only the callbacks
 * in gpu_low_backend.h.  The only submission ABI is the job builder.
 */

#include "gpu_low_core.h"

#include <stdbool.h>
#include <string.h>

#define CORE_JOB_MAX 8u

typedef struct {
    bool used;
    unsigned long long phys;
    unsigned int size;
    unsigned int flags;
    unsigned long long gpu_va;
    unsigned int last_seq;
} core_bo_t;

typedef struct {
    bool used;
    unsigned int seq;
} core_fence_t;

typedef struct {
    gpu_bo_handle_t bo;
    unsigned int offset;
    unsigned int size;
} core_job_cmd_t;

typedef struct {
    bool used;
    unsigned int engine;
    unsigned int flags;
    gpu_fence_t wait_fence;
    core_job_cmd_t cmds[GPU_LOW_MAX_JOB_CMDS];
    unsigned int cmd_count;
    gpu_bo_handle_t bos[GPU_LOW_MAX_JOB_BOS];
    unsigned int bo_count;
} core_job_t;

static const oa_gpu_low_backend_t *g_backend;
static int g_instance;
static core_bo_t g_bos[GPU_LOW_MAX_BO];
static core_fence_t g_fences[GPU_LOW_MAX_FENCE];
static core_job_t g_jobs[CORE_JOB_MAX];
static unsigned int g_last_error;
static unsigned int g_fault_count;

int gpu_low_core_register(int instance, const oa_gpu_low_backend_t *backend) {
    if (!backend) {
        return -22;
    }
    if (g_backend && g_instance != instance) {
        return -12;
    }
    if (g_backend != backend) {
        memset(g_bos, 0, sizeof(g_bos));
        memset(g_fences, 0, sizeof(g_fences));
        memset(g_jobs, 0, sizeof(g_jobs));
        g_last_error = 0;
        g_fault_count = 0;
    }
    g_backend = backend;
    g_instance = instance;
    return 0;
}

static bool core_ready(int instance) {
    return g_backend && instance == g_instance;
}

static bool core_engine_ok(unsigned int engine) {
    if (engine == 0 ||
        (engine & ~(GPU_LOW_ENGINE_RENDER | GPU_LOW_ENGINE_COMPUTE |
                    GPU_LOW_ENGINE_TRANSFER)) != 0) {
        return false;
    }
    return (engine & (engine - 1u)) == 0;
}

static core_bo_t *core_bo_get(gpu_bo_handle_t bo) {
    if (bo < 0 || bo >= (int)GPU_LOW_MAX_BO || !g_bos[bo].used) {
        return 0;
    }
    return &g_bos[bo];
}

static core_fence_t *core_fence_get(gpu_fence_t fence) {
    if (fence < 0 || fence >= (int)GPU_LOW_MAX_FENCE ||
        !g_fences[fence].used) {
        return 0;
    }
    return &g_fences[fence];
}

static core_job_t *core_job_get(gpu_job_builder_t job) {
    if (job < 0 || job >= (int)CORE_JOB_MAX || !g_jobs[job].used) {
        return 0;
    }
    return &g_jobs[job];
}

static int core_caps(int instance, gpu_low_caps_t *out) {
    if (!out || !core_ready(instance) || !g_backend->caps) {
        return -22;
    }
    gpu_low_caps_t caps;
    memset(&caps, 0, sizeof(caps));
    int rc = g_backend->caps(instance, &caps);
    if (rc != 0) {
        return rc;
    }
    caps.version = GPU_LOW_ABI_VERSION;
    caps.max_bo_count = GPU_LOW_MAX_BO;
    *out = caps;
    return 0;
}

static int core_get_param(int instance, unsigned int param,
                          unsigned long long *value) {
    if (!core_ready(instance) || !g_backend->get_param) {
        return -95;
    }
    return g_backend->get_param(instance, param, value);
}

static int core_status(int instance, gpu_low_status_t *out) {
    if (!out || !core_ready(instance)) {
        return -22;
    }
    int ready = g_backend->ready ? g_backend->ready(instance) : 1;
    if (ready < 0) {
        return ready;
    }
    out->ready = ready > 0 ? 1u : 0u;
    out->last_error = g_last_error;
    out->fault_count = g_fault_count;
    out->reserved = 0;
    return 0;
}

static int core_bo_import(int instance, const gpu_bo_desc_t *desc,
                          gpu_bo_handle_t *out) {
    if (!desc || !out || !core_ready(instance) || !g_backend->bo_import) {
        return -22;
    }
    if (desc->phys == 0 || (desc->phys & 4095ull) != 0 || desc->size == 0 ||
        (desc->size & 4095u) != 0 || desc->size > GPU_LOW_MAX_BO_BYTES ||
        (desc->flags & ~GPU_BO_FLAG_MASK) != 0) {
        return -22;
    }
    int slot = -1;
    for (int i = 0; i < (int)GPU_LOW_MAX_BO; i++) {
        if (!g_bos[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -12;
    }
    unsigned long long gpu_va = 0;
    int rc = g_backend->bo_import(instance, desc, &gpu_va);
    if (rc != 0) {
        return rc;
    }
    g_bos[slot].used = true;
    g_bos[slot].phys = desc->phys;
    g_bos[slot].size = desc->size;
    g_bos[slot].flags = desc->flags;
    g_bos[slot].gpu_va = gpu_va;
    g_bos[slot].last_seq = 0;
    *out = slot;
    return 0;
}

static int core_bo_destroy(int instance, gpu_bo_handle_t bo) {
    if (!core_ready(instance) || !core_bo_get(bo)) {
        return -22;
    }
    memset(&g_bos[bo], 0, sizeof(g_bos[bo]));
    return 0;
}

static int core_bo_gpuva(int instance, gpu_bo_handle_t bo,
                         unsigned long long *gpu_va) {
    core_bo_t *b = core_bo_get(bo);
    if (!core_ready(instance) || !gpu_va || !b) {
        return -22;
    }
    *gpu_va = b->gpu_va;
    return 0;
}

static int core_bo_cpu_prep(int instance, gpu_bo_handle_t bo,
                            unsigned int op, unsigned int timeout_ms) {
    core_bo_t *b = core_bo_get(bo);
    if (!core_ready(instance) || !b || (op & ~GPU_BO_PREP_MASK) != 0) {
        return -22;
    }
    if (b->last_seq == 0) {
        return 0;
    }
    if (op & GPU_BO_PREP_NOSYNC) {
        if (!g_backend->fence_poll) {
            return -95;
        }
        int done = g_backend->fence_poll(instance, b->last_seq);
        if (done < 0) {
            return done;
        }
        return done ? 0 : -16;
    }
    if (!g_backend->fence_wait) {
        return -95;
    }
    return g_backend->fence_wait(instance, b->last_seq, timeout_ms);
}

static int core_bo_cpu_finish(int instance, gpu_bo_handle_t bo,
                              unsigned int op) {
    if (!core_ready(instance) || !core_bo_get(bo) ||
        (op & ~GPU_BO_PREP_MASK) != 0) {
        return -22;
    }
    return 0;
}

static int core_submit_internal(unsigned int engine, unsigned int flags,
                                gpu_fence_t wait_fence,
                                const core_job_cmd_t *cmds,
                                unsigned int cmd_count,
                                const gpu_bo_handle_t *bos,
                                unsigned int bo_count,
                                gpu_fence_t *out_fence) {
    if (!out_fence || !core_engine_ok(engine) || flags != 0 ||
        cmd_count == 0 || cmd_count > GPU_LOW_MAX_JOB_CMDS ||
        !g_backend->submit) {
        return -22;
    }
    unsigned int wait_seq = 0;
    if (wait_fence != GPU_FENCE_INVALID) {
        core_fence_t *wf = core_fence_get(wait_fence);
        if (!wf) {
            return -22;
        }
        wait_seq = wf->seq;
    }
    gpu_low_cmd_t backend_cmds[GPU_LOW_MAX_JOB_CMDS];
    for (unsigned int i = 0; i < cmd_count; i++) {
        core_bo_t *bo = core_bo_get(cmds[i].bo);
        if (!bo || cmds[i].size == 0 || (cmds[i].size & 3u) != 0 ||
            (cmds[i].offset & 3u) != 0 ||
            cmds[i].size > GPU_LOW_MAX_CMD_BYTES ||
            (unsigned long long)cmds[i].offset + cmds[i].size > bo->size) {
            return -22;
        }
        backend_cmds[i].addr = bo->gpu_va + cmds[i].offset;
        backend_cmds[i].size = cmds[i].size;
    }
    for (unsigned int i = 0; i < bo_count; i++) {
        if (!core_bo_get(bos[i])) {
            return -22;
        }
    }
    int fence = -1;
    for (int i = 0; i < (int)GPU_LOW_MAX_FENCE; i++) {
        if (!g_fences[i].used) {
            fence = i;
            break;
        }
    }
    if (fence < 0) {
        return -12;
    }
    unsigned int seq = 0;
    int rc = g_backend->submit(g_instance, engine, flags, backend_cmds,
                               cmd_count, wait_seq, &seq);
    if (rc != 0 || seq == 0) {
        g_last_error = 1;
        g_fault_count++;
        return rc != 0 ? rc : -5;
    }
    g_fences[fence].used = true;
    g_fences[fence].seq = seq;
    for (unsigned int i = 0; i < cmd_count; i++) {
        g_bos[cmds[i].bo].last_seq = seq;
    }
    for (unsigned int i = 0; i < bo_count; i++) {
        g_bos[bos[i]].last_seq = seq;
    }
    g_last_error = 0;
    *out_fence = fence;
    return 0;
}

static int core_job_begin(int instance, unsigned int engine,
                          unsigned int flags, gpu_fence_t wait_fence,
                          gpu_job_builder_t *out_job) {
    if (!out_job || !core_ready(instance) || !core_engine_ok(engine) ||
        flags != 0 ||
        (wait_fence != GPU_FENCE_INVALID && !core_fence_get(wait_fence))) {
        return -22;
    }
    for (int i = 0; i < (int)CORE_JOB_MAX; i++) {
        if (!g_jobs[i].used) {
            memset(&g_jobs[i], 0, sizeof(g_jobs[i]));
            g_jobs[i].used = true;
            g_jobs[i].engine = engine;
            g_jobs[i].flags = flags;
            g_jobs[i].wait_fence = wait_fence;
            *out_job = i;
            return 0;
        }
    }
    return -12;
}

static int core_job_add_cmd(int instance, gpu_job_builder_t job,
                            gpu_bo_handle_t cmd_bo, unsigned int cmd_offset,
                            unsigned int cmd_size) {
    core_job_t *b = core_job_get(job);
    core_bo_t *bo = core_bo_get(cmd_bo);
    if (!core_ready(instance) || !b || !bo || cmd_size == 0 ||
        (cmd_size & 3u) != 0 || (cmd_offset & 3u) != 0 ||
        cmd_size > GPU_LOW_MAX_CMD_BYTES ||
        (unsigned long long)cmd_offset + cmd_size > bo->size) {
        return -22;
    }
    if (b->cmd_count >= GPU_LOW_MAX_JOB_CMDS) {
        return -12;
    }
    b->cmds[b->cmd_count].bo = cmd_bo;
    b->cmds[b->cmd_count].offset = cmd_offset;
    b->cmds[b->cmd_count].size = cmd_size;
    b->cmd_count++;
    return 0;
}

static int core_job_add_bo(int instance, gpu_job_builder_t job,
                           gpu_bo_handle_t bo, unsigned int flags) {
    core_job_t *b = core_job_get(job);
    if (!core_ready(instance) || !b || !core_bo_get(bo) ||
        (flags & ~(GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE)) != 0) {
        return -22;
    }
    if (b->bo_count >= GPU_LOW_MAX_JOB_BOS) {
        return -12;
    }
    b->bos[b->bo_count] = bo;
    b->bo_count++;
    return 0;
}

static int core_job_commit(int instance, gpu_job_builder_t job,
                           gpu_fence_t *out_fence) {
    core_job_t *b = core_job_get(job);
    if (!core_ready(instance) || !b || b->cmd_count == 0) {
        return -22;
    }
    int rc = core_submit_internal(b->engine, b->flags, b->wait_fence, b->cmds,
                                  b->cmd_count, b->bos, b->bo_count,
                                  out_fence);
    if (rc == 0) {
        memset(b, 0, sizeof(*b));
    }
    return rc;
}

static int core_job_abort(int instance, gpu_job_builder_t job) {
    if (!core_ready(instance) || !core_job_get(job)) {
        return -22;
    }
    memset(&g_jobs[job], 0, sizeof(g_jobs[job]));
    return 0;
}

static int core_fence_poll(int instance, gpu_fence_t fence) {
    core_fence_t *f = core_fence_get(fence);
    if (!core_ready(instance) || !f) {
        return -22;
    }
    if (f->seq == 0) {
        return 1;
    }
    if (!g_backend->fence_poll) {
        return -95;
    }
    return g_backend->fence_poll(instance, f->seq);
}

static int core_fence_wait(int instance, gpu_fence_t fence,
                           unsigned int timeout_ms) {
    core_fence_t *f = core_fence_get(fence);
    if (!core_ready(instance) || !f) {
        return -22;
    }
    if (f->seq == 0) {
        return 0;
    }
    if (!g_backend->fence_wait) {
        return -95;
    }
    return g_backend->fence_wait(instance, f->seq, timeout_ms);
}

static int core_fence_destroy(int instance, gpu_fence_t fence) {
    if (!core_ready(instance) || !core_fence_get(fence)) {
        return -22;
    }
    memset(&g_fences[fence], 0, sizeof(g_fences[fence]));
    return 0;
}

const oa_gpu_low_ops_t gpu_low_core_ops = {
    .device = {
        .caps = core_caps,
        .get_param = core_get_param,
        .status = core_status,
    },
    .memory = {
        .bo_import = core_bo_import,
        .bo_destroy = core_bo_destroy,
        .bo_gpuva = core_bo_gpuva,
        .bo_cpu_prep = core_bo_cpu_prep,
        .bo_cpu_finish = core_bo_cpu_finish,
    },
    .submit = {
        .job_begin = core_job_begin,
        .job_add_cmd = core_job_add_cmd,
        .job_add_bo = core_job_add_bo,
        .job_commit = core_job_commit,
        .job_abort = core_job_abort,
    },
    .sync = {
        .fence_poll = core_fence_poll,
        .fence_wait = core_fence_wait,
        .fence_destroy = core_fence_destroy,
    },
};
