/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Physical-memory mapping attributes shared by the microkernel address-space
 * implementations and the syscall layer.
 */

#ifndef OA_ASPACE_MAP_TYPE_H
#define OA_ASPACE_MAP_TYPE_H

typedef enum oa_aspace_map_type {
    OA_ASPACE_MAP_NORMAL = 0,
    OA_ASPACE_MAP_NONCACHE = 1,
    OA_ASPACE_MAP_DEVICE = 2,
} oa_aspace_map_type_t;

#endif /* OA_ASPACE_MAP_TYPE_H */
