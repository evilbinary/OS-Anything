/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Host unit test for generic gpu-low state management with a mock backend.
 */

#include "gpu_low_core.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int g_submits;
static unsigned int g_last_count;
static gpu_low_cmd_t g_last_cmds[GPU_LOW_MAX_JOB_CMDS];
static unsigned int g_last_wait_seq;
static unsigned int g_next_seq = 1;
static unsigned int g_done_seq;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "check failed at line %d: %s\n", __LINE__,       \
                    #cond);                                                  \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static int mock_caps(int instance, gpu_low_caps_t *out) {
    if (instance != 0 || !out) {
        return -22;
    }
    out->engines = GPU_LOW_ENGINE_RENDER | GPU_LOW_ENGINE_TRANSFER;
    out->flags = 0;
    out->max_bo_size = 64u * 1024u * 1024u;
    out->va_bits = 40;
    return 0;
}

static int mock_get_param(int instance, unsigned int param,
                          unsigned long long *value) {
    if (instance != 0 || !value) {
        return -22;
    }
    if (param == GPU_LOW_PARAM_CHIP_ID) {
        *value = 0x12345678ull;
        return 0;
    }
    return -95;
}

static int mock_bo_import(int instance, const gpu_bo_desc_t *desc,
                          unsigned long long *gpu_va) {
    if (instance != 0 || !desc || !gpu_va) {
        return -22;
    }
    *gpu_va = desc->phys + 0x1000ull;
    return 0;
}

static int mock_submit(int instance, unsigned int engine, unsigned int flags,
                       const gpu_low_cmd_t *cmds, unsigned int count,
                       unsigned int wait_seq, unsigned int *out_seq) {
    if (instance != 0 || !cmds || count == 0 ||
        count > GPU_LOW_MAX_JOB_CMDS || !out_seq || flags != 0) {
        return -22;
    }
    if (engine != GPU_LOW_ENGINE_TRANSFER &&
        engine != GPU_LOW_ENGINE_RENDER) {
        return -22;
    }
    g_submits++;
    g_last_count = count;
    g_last_wait_seq = wait_seq;
    for (unsigned int i = 0; i < count; i++) {
        g_last_cmds[i] = cmds[i];
    }
    *out_seq = g_next_seq++;
    return 0;
}

static int mock_fence_poll(int instance, unsigned int seq) {
    if (instance != 0) {
        return -22;
    }
    return seq <= g_done_seq ? 1 : 0;
}

static int mock_fence_wait(int instance, unsigned int seq,
                           unsigned int timeout_ms) {
    (void)timeout_ms;
    if (instance != 0) {
        return -22;
    }
    return seq <= g_done_seq ? 0 : -11;
}

static int mock_ready(int instance) {
    return instance == 0 ? 1 : 0;
}

static const oa_gpu_low_backend_t g_mock_backend = {
    .caps = mock_caps,
    .get_param = mock_get_param,
    .bo_import = mock_bo_import,
    .submit = mock_submit,
    .fence_poll = mock_fence_poll,
    .fence_wait = mock_fence_wait,
    .ready = mock_ready,
};

static int test_caps_params(void) {
    gpu_low_caps_t caps;
    memset(&caps, 0, sizeof(caps));
    CHECK(gpu_low_core_ops.device.caps(0, &caps) == 0);
    CHECK(caps.version == GPU_LOW_ABI_VERSION);
    CHECK(caps.engines ==
          (GPU_LOW_ENGINE_RENDER | GPU_LOW_ENGINE_TRANSFER));
    CHECK(caps.max_bo_count == GPU_LOW_MAX_BO);
    CHECK(caps.va_bits == 40);
    CHECK(gpu_low_core_ops.device.caps(1, &caps) == -22);

    unsigned long long value = 0;
    CHECK(gpu_low_core_ops.device.get_param(0, GPU_LOW_PARAM_CHIP_ID,
                                            &value) == 0);
    CHECK(value == 0x12345678ull);
    CHECK(gpu_low_core_ops.device.get_param(0, GPU_LOW_PARAM_GMEM_SIZE,
                                            &value) == -95);
    return 0;
}

static int test_job_builder(void) {
    gpu_bo_desc_t desc = {
        .phys = 0x2000ull,
        .size = 4096u,
        .flags = GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE,
    };
    gpu_bo_handle_t bo = GPU_BO_INVALID;
    CHECK(gpu_low_core_ops.memory.bo_import(0, &desc, &bo) == 0);
    CHECK(bo == 0);

    unsigned long long gpu_va = 0;
    CHECK(gpu_low_core_ops.memory.bo_gpuva(0, bo, &gpu_va) == 0);
    CHECK(gpu_va == 0x3000ull);

    desc.phys = 0x1001ull;
    gpu_bo_handle_t bad = GPU_BO_INVALID;
    CHECK(gpu_low_core_ops.memory.bo_import(0, &desc, &bad) == -22);

    gpu_job_builder_t job = GPU_JOB_INVALID;
    gpu_fence_t fence = GPU_FENCE_INVALID;
    int before = g_submits;
    CHECK(gpu_low_core_ops.submit.job_begin(0, GPU_LOW_ENGINE_TRANSFER, 0,
                                            GPU_FENCE_INVALID, &job) == 0);
    CHECK(gpu_low_core_ops.submit.job_add_cmd(0, job, bo, 0, 16u) == 0);
    CHECK(gpu_low_core_ops.submit.job_commit(0, job, &fence) == 0);
    CHECK(g_submits == before + 1);
    CHECK(g_last_count == 1);
    CHECK(g_last_cmds[0].addr == 0x3000ull);
    CHECK(g_last_cmds[0].size == 16u);
    CHECK(g_last_wait_seq == 0);
    CHECK(fence == 0);

    CHECK(gpu_low_core_ops.sync.fence_poll(0, fence) == 0);
    CHECK(gpu_low_core_ops.memory.bo_cpu_prep(0, bo, GPU_BO_PREP_NOSYNC,
                                              0) == -16);
    g_done_seq = 1;
    CHECK(gpu_low_core_ops.sync.fence_wait(0, fence, 1000u) == 0);
    CHECK(gpu_low_core_ops.sync.fence_poll(0, fence) == 1);
    CHECK(gpu_low_core_ops.memory.bo_cpu_prep(0, bo, GPU_BO_PREP_READ,
                                              1000u) == 0);
    CHECK(gpu_low_core_ops.memory.bo_cpu_finish(0, bo,
                                                GPU_BO_PREP_READ) == 0);
    CHECK(gpu_low_core_ops.sync.fence_destroy(0, fence) == 0);
    CHECK(gpu_low_core_ops.memory.bo_destroy(0, bo) == 0);
    return 0;
}

static int test_multi_cmd_job(void) {
    gpu_bo_desc_t desc = {
        .phys = 0x4000ull,
        .size = 8192u,
        .flags = GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE,
    };
    gpu_bo_handle_t a = GPU_BO_INVALID;
    gpu_bo_handle_t b = GPU_BO_INVALID;
    CHECK(gpu_low_core_ops.memory.bo_import(0, &desc, &a) == 0);
    desc.phys = 0x8000ull;
    desc.size = 4096u;
    CHECK(gpu_low_core_ops.memory.bo_import(0, &desc, &b) == 0);

    gpu_job_builder_t job = GPU_JOB_INVALID;
    CHECK(gpu_low_core_ops.submit.job_begin(0, GPU_LOW_ENGINE_RENDER, 0,
                                            GPU_FENCE_INVALID, &job) == 0);
    CHECK(gpu_low_core_ops.submit.job_add_cmd(0, job, a, 0, 16u) == 0);
    CHECK(gpu_low_core_ops.submit.job_add_cmd(0, job, b, 0, 8u) == 0);
    CHECK(gpu_low_core_ops.submit.job_add_bo(0, job, b,
                                             GPU_BO_FLAG_WRITE) == 0);

    gpu_fence_t fence = GPU_FENCE_INVALID;
    CHECK(gpu_low_core_ops.submit.job_commit(0, job, &fence) == 0);
    CHECK(g_last_count == 2);
    CHECK(g_last_cmds[0].addr == 0x5000ull);
    CHECK(g_last_cmds[0].size == 16u);
    CHECK(g_last_cmds[1].addr == 0x9000ull);
    CHECK(g_last_cmds[1].size == 8u);

    g_done_seq = 2;
    CHECK(gpu_low_core_ops.memory.bo_cpu_prep(0, b, GPU_BO_PREP_READ,
                                              1000u) == 0);
    CHECK(gpu_low_core_ops.sync.fence_wait(0, fence, 1000u) == 0);
    CHECK(gpu_low_core_ops.sync.fence_destroy(0, fence) == 0);

    CHECK(gpu_low_core_ops.submit.job_begin(0, GPU_LOW_ENGINE_RENDER, 0,
                                            GPU_FENCE_INVALID, &job) == 0);
    CHECK(gpu_low_core_ops.submit.job_add_cmd(0, job, a, 0, 16u) == 0);
    CHECK(gpu_low_core_ops.submit.job_abort(0, job) == 0);
    gpu_fence_t bad_fence = GPU_FENCE_INVALID;
    CHECK(gpu_low_core_ops.submit.job_commit(0, job, &bad_fence) < 0);

    CHECK(gpu_low_core_ops.memory.bo_destroy(0, a) == 0);
    CHECK(gpu_low_core_ops.memory.bo_destroy(0, b) == 0);
    return 0;
}

static int test_bo_table_limit(void) {
    gpu_bo_handle_t handles[GPU_LOW_MAX_BO];
    for (unsigned int i = 0; i < GPU_LOW_MAX_BO; i++) {
        gpu_bo_desc_t desc = {
            .phys = 0x100000ull + (unsigned long long)i * 4096ull,
            .size = 4096u,
            .flags = GPU_BO_FLAG_READ,
        };
        CHECK(gpu_low_core_ops.memory.bo_import(0, &desc,
                                                &handles[i]) == 0);
    }
    gpu_bo_desc_t extra = {
        .phys = 0x100000ull + (unsigned long long)GPU_LOW_MAX_BO * 4096ull,
        .size = 4096u,
        .flags = GPU_BO_FLAG_READ,
    };
    gpu_bo_handle_t overflow = GPU_BO_INVALID;
    CHECK(gpu_low_core_ops.memory.bo_import(0, &extra, &overflow) == -12);
    for (unsigned int i = 0; i < GPU_LOW_MAX_BO; i++) {
        CHECK(gpu_low_core_ops.memory.bo_destroy(0, handles[i]) == 0);
    }
    return 0;
}

int main(void) {
    CHECK(gpu_low_core_register(0, 0) == -22);
    CHECK(gpu_low_core_register(0, &g_mock_backend) == 0);
    CHECK(gpu_low_core_register(1, &g_mock_backend) == -12);
    if (test_caps_params() != 0 || test_job_builder() != 0 ||
        test_multi_cmd_job() != 0 || test_bo_table_limit() != 0) {
        return 1;
    }
    printf("gpu-low-core unit tests passed\n");
    return 0;
}
