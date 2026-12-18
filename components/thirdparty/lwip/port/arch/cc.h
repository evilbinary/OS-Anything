/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * lwIP compiler/platform abstraction for the OS-Anything userland port.
 */

#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H

#include <stddef.h>
#include <stdint.h>
#include "mk.h"

#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_CTYPE_H  1
#define LWIP_NO_INTTYPES_H 1

#ifndef INT_MAX
#define INT_MAX 2147483647
#endif
#if defined(__aarch64__) || defined(ARM64)
typedef long ssize_t;
#else
typedef int ssize_t;
#endif
#define __DEFINED_ssize_t
#ifndef SSIZE_MAX
#define SSIZE_MAX 2147483647
#endif

#define PACK_STRUCT_BEGIN
#define PACK_STRUCT_END
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define PACK_STRUCT_FIELD(x) x

#define LWIP_PLATFORM_DIAG(x) do { (void)0; } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { \
        mk_console_puts("lwip assert: "); \
        mk_console_puts(x); \
        mk_console_puts("\n"); \
    } while (0)

unsigned int tcpip_rand(void);
#define LWIP_RAND() tcpip_rand()

#endif /* LWIP_ARCH_CC_H */
