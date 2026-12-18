/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal <stdio.h> shadow for lwIP core.  Overflow checks are disabled, so
 * only the snprintf declaration is needed.
 */

#ifndef OA_LWIP_PORT_STDIO_H
#define OA_LWIP_PORT_STDIO_H

#include <stddef.h>

int snprintf(char *str, size_t size, const char *fmt, ...);

#endif
