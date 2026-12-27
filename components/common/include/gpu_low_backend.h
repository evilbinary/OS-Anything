/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal GPU hardware backend contract for the generic gpu-low state
 * manager.  Drivers only implement hardware-specific operations; BO/fence/
 * job handle state and validation stay in gpu_low_core.
 */

#ifndef OA_GPU_LOW_BACKEND_H
#define OA_GPU_LOW_BACKEND_H

#include "gpu_low.h"

typedef struct gpu_low_cmd {
    unsigned long long addr; /* GPU VA of command buffer */
    unsigned int size;       /* bytes */
} gpu_low_cmd_t;

typedef struct oa_gpu_low_backend {
    int (*caps)(int instance, gpu_low_caps_t *out);
    int (*get_param)(int instance, unsigned int param,
                     unsigned long long *value);
    /* Bind imported physical BO and return its GPU VA. */
    int (*bo_import)(int instance, const gpu_bo_desc_t *desc,
                     unsigned long long *gpu_va);
    /* Enqueue command buffers asynchronously; return nonzero fence seq. */
    int (*submit)(int instance, unsigned int engine, unsigned int flags,
                  const gpu_low_cmd_t *cmds, unsigned int count,
                  unsigned int wait_seq, unsigned int *out_seq);
    /* 1 done, 0 pending, negative error. */
    int (*fence_poll)(int instance, unsigned int seq);
    /* 0 done, negative timeout/error. */
    int (*fence_wait)(int instance, unsigned int seq,
                      unsigned int timeout_ms);
    /* >0 ready for gpu_low_status(); NULL means ready. */
    int (*ready)(int instance);
} oa_gpu_low_backend_t;

#endif /* OA_GPU_LOW_BACKEND_H */
