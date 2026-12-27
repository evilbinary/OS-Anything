/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu-low.v1 user-space client.  It reuses the gpu_open() device handle and
 * dispatches either to oa_gpu_ops_t.low (direct binding) or to the GPU
 * service's gpu-low IPC operations on the same endpoint as gpu.v1.
 */

#include "gpu_low.h"
#include "gpu_low_ops.h"
#include "gpu_client.h"
#include "gpu_low_ipc.h"
#include "mk.h"
#include "oa_gpu_app.generated.h"

#define OA_GPU_LOW_WEAK __attribute__((weak))

static int g_low_call_ep;

static long gpu_low_call(mk_msg_t *msg) {
    if (!msg || g_low_call_ep <= 0) {
        return GPU_LOW_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_low_call_ep, msg);
}

#include "gpu_low_ipc_client.generated.h"

OA_GPU_LOW_WEAK int gpu_low_caps(int dev, gpu_low_caps_t *out) {
    gpu_client_binding_t b;
    if (!out || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->device.caps
                   ? b.ops->low->device.caps(b.instance, out)
                   : -95;
    }
    mk_msg_t msg;
    gpu_low_ipc_encode_caps(&msg, b.remote_dev);
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    out->version = (unsigned int)msg.words[0];
    out->engines = (unsigned int)msg.words[1];
    out->flags = (unsigned int)msg.words[2];
    out->max_bo_size = (unsigned int)msg.words[3];
    out->max_bo_count = (unsigned int)msg.words[4];
    out->va_bits = (unsigned int)msg.words[5];
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_bo_import(int dev, const gpu_bo_desc_t *desc,
                                      gpu_bo_handle_t *out) {
    gpu_client_binding_t b;
    if (!desc || !out || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->memory.bo_import
                   ? b.ops->low->memory.bo_import(b.instance, desc, out)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_bo_import(b.remote_dev, desc->phys, desc->size,
                                    desc->flags);
    if (rc < 0) {
        return (int)rc;
    }
    *out = (gpu_bo_handle_t)rc;
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_bo_destroy(int dev, gpu_bo_handle_t bo) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->memory.bo_destroy
                   ? b.ops->low->memory.bo_destroy(b.instance, bo)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_bo_destroy(b.remote_dev, bo);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_bo_gpuva(int dev, gpu_bo_handle_t bo,
                                     unsigned long long *gpu_va) {
    gpu_client_binding_t b;
    if (!gpu_va || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->memory.bo_gpuva
                   ? b.ops->low->memory.bo_gpuva(b.instance, bo, gpu_va)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_bo_gpuva(b.remote_dev, bo);
    if (rc < 0) {
        return (int)rc;
    }
    *gpu_va = (unsigned long long)(unsigned long)rc;
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_fence_poll(int dev, gpu_fence_t fence) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->sync.fence_poll
                   ? b.ops->low->sync.fence_poll(b.instance, fence)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_fence_poll(b.remote_dev, fence);
    return rc < 0 ? (int)rc : (int)rc;
}

OA_GPU_LOW_WEAK int gpu_low_fence_wait(int dev, gpu_fence_t fence,
                                       unsigned int timeout_ms) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->sync.fence_wait
                   ? b.ops->low->sync.fence_wait(b.instance, fence,
                                                 timeout_ms)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_fence_wait(b.remote_dev, fence, timeout_ms);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_fence_destroy(int dev, gpu_fence_t fence) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->sync.fence_destroy
                   ? b.ops->low->sync.fence_destroy(b.instance, fence)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_fence_destroy(b.remote_dev, fence);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_status(int dev, gpu_low_status_t *out) {
    gpu_client_binding_t b;
    if (!out || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->device.status
                   ? b.ops->low->device.status(b.instance, out)
                   : -95;
    }
    mk_msg_t msg;
    gpu_low_ipc_encode_status(&msg, b.remote_dev);
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    out->ready = (unsigned int)msg.words[0];
    out->last_error = (unsigned int)msg.words[1];
    out->fault_count = (unsigned int)msg.words[2];
    out->reserved = (unsigned int)msg.words[3];
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_get_param(int dev, unsigned int param,
                                      unsigned long long *value) {
    gpu_client_binding_t b;
    if (!value || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->device.get_param
                   ? b.ops->low->device.get_param(b.instance, param, value)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_param(b.remote_dev, param);
    if (rc < 0) {
        return (int)rc;
    }
    *value = (unsigned long long)(unsigned long)rc;
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_bo_cpu_prep(int dev, gpu_bo_handle_t bo,
                                        unsigned int op,
                                        unsigned int timeout_ms) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->memory.bo_cpu_prep
                   ? b.ops->low->memory.bo_cpu_prep(b.instance, bo, op,
                                                    timeout_ms)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_bo_cpu_prep(b.remote_dev, bo, op, timeout_ms);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_bo_cpu_finish(int dev, gpu_bo_handle_t bo,
                                          unsigned int op) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->memory.bo_cpu_finish
                   ? b.ops->low->memory.bo_cpu_finish(b.instance, bo, op)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_bo_cpu_finish(b.remote_dev, bo, op);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_job_begin(int dev, unsigned int engine,
                                      unsigned int flags,
                                      gpu_fence_t wait_fence,
                                      gpu_job_builder_t *out_job) {
    gpu_client_binding_t b;
    if (!out_job || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->submit.job_begin
                   ? b.ops->low->submit.job_begin(b.instance, engine, flags,
                                                  wait_fence, out_job)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_job_begin(b.remote_dev, engine, flags, wait_fence);
    if (rc < 0) {
        return (int)rc;
    }
    *out_job = (gpu_job_builder_t)rc;
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_job_add_cmd(int dev, gpu_job_builder_t job,
                                        gpu_bo_handle_t cmd_bo,
                                        unsigned int cmd_offset,
                                        unsigned int cmd_size) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->submit.job_add_cmd
                   ? b.ops->low->submit.job_add_cmd(b.instance, job, cmd_bo,
                                                    cmd_offset, cmd_size)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_job_add_cmd(b.remote_dev, job, cmd_bo, cmd_offset,
                                      cmd_size);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_job_add_bo(int dev, gpu_job_builder_t job,
                                       gpu_bo_handle_t bo,
                                       unsigned int flags) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->submit.job_add_bo
                   ? b.ops->low->submit.job_add_bo(b.instance, job, bo,
                                                   flags)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_job_add_bo(b.remote_dev, job, bo, flags);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_LOW_WEAK int gpu_low_job_commit(int dev, gpu_job_builder_t job,
                                       gpu_fence_t *out_fence) {
    gpu_client_binding_t b;
    if (!out_fence || gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->submit.job_commit
                   ? b.ops->low->submit.job_commit(b.instance, job,
                                                   out_fence)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_job_commit(b.remote_dev, job);
    if (rc < 0) {
        return (int)rc;
    }
    *out_fence = (gpu_fence_t)rc;
    return 0;
}

OA_GPU_LOW_WEAK int gpu_low_job_abort(int dev, gpu_job_builder_t job) {
    gpu_client_binding_t b;
    if (gpu_client_binding_get(dev, &b) != 0) {
        return -22;
    }
    if (b.binding == OA_GPU_BINDING_DIRECT) {
        return b.ops && b.ops->low && b.ops->low->submit.job_abort
                   ? b.ops->low->submit.job_abort(b.instance, job)
                   : -95;
    }
    g_low_call_ep = b.endpoint;
    long rc = gpu_low_ipc_job_abort(b.remote_dev, job);
    return rc < 0 ? (int)rc : 0;
}
