/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpu-low.ipc; do not edit.
 */

#ifndef OA_GPU_LOW_IPC_DISPATCH_GENERATED_H
#define OA_GPU_LOW_IPC_DISPATCH_GENERATED_H

static const gpu_low_ipc_op_t g_gpu_low_ipc_dispatch[] = {
    {GPU_LOW_IPC_OP_CAPS, op_low_caps},
    {GPU_LOW_IPC_OP_BO_IMPORT, op_low_bo_import},
    {GPU_LOW_IPC_OP_BO_DESTROY, op_low_bo_destroy},
    {GPU_LOW_IPC_OP_BO_GPUVA, op_low_bo_gpuva},
    {GPU_LOW_IPC_OP_FENCE_POLL, op_low_fence_poll},
    {GPU_LOW_IPC_OP_FENCE_WAIT, op_low_fence_wait},
    {GPU_LOW_IPC_OP_FENCE_DESTROY, op_low_fence_destroy},
    {GPU_LOW_IPC_OP_STATUS, op_low_status},
    {GPU_LOW_IPC_OP_PARAM, op_low_param},
    {GPU_LOW_IPC_OP_BO_CPU_PREP, op_low_bo_cpu_prep},
    {GPU_LOW_IPC_OP_BO_CPU_FINISH, op_low_bo_cpu_finish},
    {GPU_LOW_IPC_OP_JOB_BEGIN, op_low_job_begin},
    {GPU_LOW_IPC_OP_JOB_ADD_CMD, op_low_job_add_cmd},
    {GPU_LOW_IPC_OP_JOB_ADD_BO, op_low_job_add_bo},
    {GPU_LOW_IPC_OP_JOB_COMMIT, op_low_job_commit},
    {GPU_LOW_IPC_OP_JOB_ABORT, op_low_job_abort},
};

#define GPU_LOW_IPC_DISPATCH_COUNT \
    (sizeof(g_gpu_low_ipc_dispatch) / sizeof(g_gpu_low_ipc_dispatch[0]))

#endif /* OA_GPU_LOW_IPC_DISPATCH_GENERATED_H */
