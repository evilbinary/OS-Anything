/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal Linux kernel UAPI integer types for Mesa's drm-uapi headers on
 * the freestanding OSA toolchain (which uses musl headers, not Linux headers).
 */
#ifndef OA_MESA_LINUX_TYPES_H
#define OA_MESA_LINUX_TYPES_H

#include <stdint.h>
#include <stddef.h>

typedef int8_t __s8;
typedef uint8_t __u8;
typedef int16_t __s16;
typedef uint16_t __u16;
typedef int32_t __s32;
typedef uint32_t __u32;
typedef int64_t __s64;
typedef uint64_t __u64;
typedef size_t __kernel_size_t;

#endif
