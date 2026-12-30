/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "usercopy.h"
#include "user_layout.h"

#define OA_EFAULT (-14)

void *memcpy(void *dst, const void *src, unsigned long n);

static int range_ok(unsigned long start, unsigned long len,
                    unsigned long min, unsigned long max) {
    if (start < min) {
        return 0;
    }
    if (len == 0) {
        return start <= max;
    }
    if (start + len < start) {
        return 0;
    }
    return start + len <= max;
}

int user_range_ok(const void *ptr, unsigned long len) {
    unsigned long start = (unsigned long)ptr;
    return range_ok(start, len, OA_USER_MIN, OA_USER_MAX) ||
           range_ok(start, len, OA_USER_EXT_CODE_BASE,
                    OA_USER_EXT_CODE_MAX) ||
           range_ok(start, len, OA_USER_EXT_DATA_BASE,
                    OA_USER_EXT_DATA_MAX) ||
           range_ok(start, len, OA_USER_PHYS_BASE, OA_USER_PHYS_MAX)
#if defined(OA_HOST_SIM)
           || range_ok(start, len, OA_HOST_MAIN_BASE, OA_HOST_MAIN_MAX)
#endif
        ;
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
