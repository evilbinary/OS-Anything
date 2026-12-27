/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Generic gpu-low state manager shared by GPU drivers/services.
 */

#ifndef OA_GPU_LOW_CORE_H
#define OA_GPU_LOW_CORE_H

#include "gpu_low.h"
#include "gpu_low_ops.h"
#include "gpu_low_backend.h"

/* Register the active hardware backend (one device per service process). */
int gpu_low_core_register(int instance,
                          const oa_gpu_low_backend_t *backend);

/* Ops table implementing gpu-low.v1 on top of the registered backend. */
extern const oa_gpu_low_ops_t gpu_low_core_ops;

#endif /* OA_GPU_LOW_CORE_H */
