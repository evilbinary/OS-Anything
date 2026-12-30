/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpu-low.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "gpu_low_ipc.h"

#include "gpu_low_ipc_wire.generated.h"

long gpu_low_ipc_caps_status(int dev) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_caps(&msg, dev);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_bo_import(int dev, unsigned long long phys, unsigned int size, unsigned int flags) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_bo_import(&msg, dev, phys, size, flags);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_low_ipc_bo_destroy(int dev, int bo) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_bo_destroy(&msg, dev, bo);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_bo_gpuva(int dev, int bo) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_bo_gpuva(&msg, dev, bo);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_low_ipc_fence_poll(int dev, int fence) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_fence_poll(&msg, dev, fence);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_low_ipc_fence_wait(int dev, int fence, unsigned int timeout_ms) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_fence_wait(&msg, dev, fence, timeout_ms);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_fence_destroy(int dev, int fence) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_fence_destroy(&msg, dev, fence);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_status_status(int dev) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_status(&msg, dev);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_param(int dev, unsigned int param) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_param(&msg, dev, param);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_low_ipc_bo_cpu_prep(int dev, int bo, unsigned int op, unsigned int timeout_ms) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_bo_cpu_prep(&msg, dev, bo, op, timeout_ms);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_bo_cpu_finish(int dev, int bo, unsigned int op) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_bo_cpu_finish(&msg, dev, bo, op);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_job_begin(int dev, unsigned int engine, unsigned int flags, int wait_fence) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_job_begin(&msg, dev, engine, flags, wait_fence);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_low_ipc_job_add_cmd(int dev, int job, int cmd_bo, unsigned int cmd_offset, unsigned int cmd_size) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_job_add_cmd(&msg, dev, job, cmd_bo, cmd_offset, cmd_size);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_job_add_bo(int dev, int job, int bo, unsigned int flags) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_job_add_bo(&msg, dev, job, bo, flags);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long gpu_low_ipc_job_commit(int dev, int job) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_job_commit(&msg, dev, job);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long gpu_low_ipc_job_abort(int dev, int job) {
    oa_ipc_msg_t msg;
    gpu_low_ipc_encode_job_abort(&msg, dev, job);
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
