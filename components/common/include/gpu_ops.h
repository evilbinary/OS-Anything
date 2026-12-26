/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * Internal GPU driver ops adapter.  This is a C-level implementation detail,
 * not a public YAML interface.
 */

#ifndef OA_GPU_OPS_H
#define OA_GPU_OPS_H

#include "gpu.h"

typedef struct oa_gpu_ops {
    int (*init)(int instance);
    int (*info)(int instance, gpu_info_t *out);
} oa_gpu_ops_t;

#endif /* OA_GPU_OPS_H */
