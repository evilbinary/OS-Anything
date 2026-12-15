/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Shared fixed-width types and status codes for capability/runtime ABIs.
 */

#ifndef OA_TYPES_H
#define OA_TYPES_H

#include <stdint.h>

typedef int32_t oa_status_t;
typedef uint8_t oa_u8_t;
typedef uint32_t oa_u32_t;
typedef uint64_t oa_u64_t;
typedef int32_t oa_i32_t;

#define OA_OK 0
#define OA_EPERM (-1)
#define OA_ENOENT (-2)
#define OA_ENOMEM (-12)
#define OA_EBUSY (-16)
#define OA_EINVAL (-22)
#define OA_ENOTSUP (-95)

#endif
