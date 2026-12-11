/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "usercopy.h"

#define OA_USER_MIN 0x48000000UL
#define OA_USER_MAX 0x48800000UL
#define OA_EFAULT (-14)

void *memcpy(void *dst, const void *src, unsigned long n);

int user_range_ok(const void *ptr, unsigned long len) {
    unsigned long start = (unsigned long)ptr;
    if (start < OA_USER_MIN) {
        return 0;
    }
    if (len == 0) {
        return start <= OA_USER_MAX;
    }
    if (start + len < start) {
        return 0;
    }
    return start + len <= OA_USER_MAX;
}

int copy_from_user(void *dst, const void *src, unsigned long len) {
    if (!dst || !src || !user_range_ok(src, len)) {
        return OA_EFAULT;
    }
    memcpy(dst, src, len);
    return 0;
}

int copy_to_user(void *dst, const void *src, unsigned long len) {
    if (!dst || !src || !user_range_ok(dst, len)) {
        return OA_EFAULT;
    }
    memcpy(dst, src, len);
    return 0;
}
