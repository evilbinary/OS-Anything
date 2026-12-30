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

#ifndef OA_GPU_LOW_IPC_WIRE_GENERATED_H
#define OA_GPU_LOW_IPC_WIRE_GENERATED_H

static inline void gpu_low_ipc_put_string(oa_ipc_msg_t *msg, unsigned int word,
                                          const char *text, unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    if (max < cap) {
        cap = max;
    }
    unsigned long i = 0;
    if (text) {
        while (text[i] && i + 1 < cap) {
            dst[i] = (unsigned char)text[i];
            i++;
        }
    }
    dst[i] = 0;
}

static inline int gpu_low_ipc_get_string(const oa_ipc_msg_t *msg,
                                         unsigned int word, char *out,
                                         unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    unsigned long i = 0;
    if (!out || max == 0) {
        return -1;
    }
    while (i + 1 < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
    return (int)i;
}

static inline void gpu_low_ipc_put_bytes(oa_ipc_msg_t *msg, unsigned int word,
                                         const void *data, unsigned long len,
                                         unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    const unsigned char *src = (const unsigned char *)data;
    if (!src) {
        return;
    }
    if (max < cap) {
        cap = max;
    }
    if (len > cap) {
        len = cap;
    }
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = src[i];
    }
}

static inline unsigned long gpu_low_ipc_get_bytes(const oa_ipc_msg_t *msg,
                                                  unsigned int word, void *out,
                                                  unsigned long len, unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(OA_IPC_MSG_WORDS - word) * sizeof(unsigned long);
    unsigned char *dst = (unsigned char *)out;
    if (!dst) {
        return 0;
    }
    if (max < cap) {
        cap = max;
    }
    if (len > cap) {
        len = cap;
    }
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = src[i];
    }
    return len;
}

static inline void gpu_low_ipc_encode_caps(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_CAPS;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void gpu_low_ipc_encode_bo_import(oa_ipc_msg_t *msg, int dev, unsigned long long phys, unsigned int size, unsigned int flags) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_BO_IMPORT;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(phys);
    msg->words[2] = (unsigned long)(size);
    msg->words[3] = (unsigned long)(flags);
}

static inline void gpu_low_ipc_encode_bo_destroy(oa_ipc_msg_t *msg, int dev, int bo) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_BO_DESTROY;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(bo);
}

static inline void gpu_low_ipc_encode_bo_gpuva(oa_ipc_msg_t *msg, int dev, int bo) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_BO_GPUVA;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(bo);
}

static inline void gpu_low_ipc_encode_fence_poll(oa_ipc_msg_t *msg, int dev, int fence) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_FENCE_POLL;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(fence);
}

static inline void gpu_low_ipc_encode_fence_wait(oa_ipc_msg_t *msg, int dev, int fence, unsigned int timeout_ms) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_FENCE_WAIT;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(fence);
    msg->words[2] = (unsigned long)(timeout_ms);
}

static inline void gpu_low_ipc_encode_fence_destroy(oa_ipc_msg_t *msg, int dev, int fence) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_FENCE_DESTROY;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(fence);
}

static inline void gpu_low_ipc_encode_status(oa_ipc_msg_t *msg, int dev) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_STATUS;
    msg->words[0] = (unsigned long)(long)(dev);
}

static inline void gpu_low_ipc_encode_param(oa_ipc_msg_t *msg, int dev, unsigned int param) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_PARAM;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(param);
}

static inline void gpu_low_ipc_encode_bo_cpu_prep(oa_ipc_msg_t *msg, int dev, int bo, unsigned int op, unsigned int timeout_ms) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_BO_CPU_PREP;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(bo);
    msg->words[2] = (unsigned long)(op);
    msg->words[3] = (unsigned long)(timeout_ms);
}

static inline void gpu_low_ipc_encode_bo_cpu_finish(oa_ipc_msg_t *msg, int dev, int bo, unsigned int op) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_BO_CPU_FINISH;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(bo);
    msg->words[2] = (unsigned long)(op);
}

static inline void gpu_low_ipc_encode_job_begin(oa_ipc_msg_t *msg, int dev, unsigned int engine, unsigned int flags, int wait_fence) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_JOB_BEGIN;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(engine);
    msg->words[2] = (unsigned long)(flags);
    msg->words[3] = (unsigned long)(long)(wait_fence);
}

static inline void gpu_low_ipc_encode_job_add_cmd(oa_ipc_msg_t *msg, int dev, int job, int cmd_bo, unsigned int cmd_offset, unsigned int cmd_size) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_JOB_ADD_CMD;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(job);
    msg->words[2] = (unsigned long)(long)(cmd_bo);
    msg->words[3] = (unsigned long)(cmd_offset);
    msg->words[4] = (unsigned long)(cmd_size);
}

static inline void gpu_low_ipc_encode_job_add_bo(oa_ipc_msg_t *msg, int dev, int job, int bo, unsigned int flags) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_JOB_ADD_BO;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(job);
    msg->words[2] = (unsigned long)(long)(bo);
    msg->words[3] = (unsigned long)(flags);
}

static inline void gpu_low_ipc_encode_job_commit(oa_ipc_msg_t *msg, int dev, int job) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_JOB_COMMIT;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(job);
}

static inline void gpu_low_ipc_encode_job_abort(oa_ipc_msg_t *msg, int dev, int job) {
    __builtin_memset(msg, 0, sizeof(*msg));
    msg->label = GPU_LOW_IPC_OP_JOB_ABORT;
    msg->words[0] = (unsigned long)(long)(dev);
    msg->words[1] = (unsigned long)(long)(job);
}

#endif /* OA_GPU_LOW_IPC_WIRE_GENERATED_H */
