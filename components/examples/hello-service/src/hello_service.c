/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 */

#include "hello.h"

int hello_format(char *buf, unsigned long len) {
    if (!buf || len == 0) {
        return HELLO_EINVAL;
    }
    const char *text = "hello from hello.v1";
    unsigned long i = 0;
    while (text[i] && i + 1 < len) {
        buf[i] = text[i];
        i++;
    }
    buf[i] = 0;
    return (int)i;
}
