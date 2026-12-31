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
#include "libuser.h"

#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_CTYPE_H  1
#define LWIP_NO_INTTYPES_H 1

#ifndef INT_MAX
#define INT_MAX 2147483647
#endif
#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 8
#if defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ < 8
typedef long long ssize_t;
#else
typedef long ssize_t;
#endif
#else
typedef long ssize_t;
#endif
#define __DEFINED_ssize_t
#ifndef SSIZE_MAX
#if defined(__SIZEOF_POINTER__) && __SIZEOF_POINTER__ == 8
#define SSIZE_MAX 0x7fffffffffffffffLL
#else
#define SSIZE_MAX 2147483647L
#endif
#endif

#define PACK_STRUCT_BEGIN
#define PACK_STRUCT_END
#define PACK_STRUCT_STRUCT __attribute__((packed))
#define PACK_STRUCT_FIELD(x) x

#define LWIP_PLATFORM_DIAG(x) do { (void)0; } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { \
        oa_puts("lwip assert: "); \
        oa_puts(x); \
        oa_puts("\n"); \
    } while (0)

unsigned int tcpip_rand(void);
#define LWIP_RAND() tcpip_rand()

#endif /* LWIP_ARCH_CC_H */
