/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Minimal freestanding integer/string formatting shared by kernel and
 * firmware components.  No FILE objects, floating point or allocation.
 */

#ifndef OA_LIBC_STDIO_H
#define OA_LIBC_STDIO_H

#include <stddef.h>
#include <stdarg.h>

int vsnprintf(char *buf, size_t size, const char *fmt, va_list args);
int snprintf(char *buf, size_t size, const char *fmt, ...);
int sprintf(char *buf, const char *fmt, ...);

#endif /* OA_LIBC_STDIO_H */
