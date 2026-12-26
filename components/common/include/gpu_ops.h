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
#include "gpu_low_ops.h"

/*
 * Optional composition callback table.  Drivers expose the same vendor-neutral
 * surface/blit contract here; callers can query capabilities and fall back to
 * software when a GPU lacks an operation.
 */
typedef struct oa_gpu_comp_ops {
    int (*caps)(int instance, gpu_comp_caps_t *out);
    int (*fill)(int instance, const gpu_surface_t *dst,
                const gpu_rect_t *rect, unsigned int color);
    int (*blit)(int instance, const gpu_surface_t *src,
                const gpu_rect_t *src_rect, const gpu_surface_t *dst,
                const gpu_rect_t *dst_rect, unsigned int flags);
    int (*sync)(int instance);
} oa_gpu_comp_ops_t;

typedef struct oa_gpu_ops {
    int (*init)(int instance);
    int (*info)(int instance, gpu_info_t *out);
    const oa_gpu_comp_ops_t *comp; /* optional high-level composition */
    const oa_gpu_low_ops_t *low;   /* optional low-level BO/submit */
} oa_gpu_ops_t;

#endif /* OA_GPU_OPS_H */
