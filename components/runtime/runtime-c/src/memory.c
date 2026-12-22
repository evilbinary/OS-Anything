/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Shared freestanding memory routines.
 */

#include "string.h"

void *memset(void *dst, int c, oa_size_t n) {
    unsigned char *d = (unsigned char *)dst;
    unsigned char byte = (unsigned char)c;
    while (n && (((unsigned long)d) & (sizeof(unsigned long) - 1))) {
        *d++ = byte;
        n--;
    }
    if (n >= sizeof(unsigned long)) {
        unsigned long word = 0;
        for (unsigned long i = 0; i < sizeof(unsigned long); i++) {
            word |= ((unsigned long)byte) << (i * 8);
        }
        unsigned long *dw = (unsigned long *)d;
        while (n >= sizeof(unsigned long)) {
            *dw++ = word;
            n -= sizeof(unsigned long);
        }
        d = (unsigned char *)dw;
    }
    while (n--) {
        *d++ = byte;
    }
    return dst;
}

void *memcpy(void *dst, const void *src, oa_size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n && ((((unsigned long)d) | ((unsigned long)s)) &
                 (sizeof(unsigned long) - 1))) {
        *d++ = *s++;
        n--;
    }
    if (n >= sizeof(unsigned long)) {
        unsigned long *dw = (unsigned long *)d;
        const unsigned long *sw = (const unsigned long *)s;
        while (n >= sizeof(unsigned long)) {
            *dw++ = *sw++;
            n -= sizeof(unsigned long);
        }
        d = (unsigned char *)dw;
        s = (const unsigned char *)sw;
    }
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

void *memmove(void *dst, const void *src, oa_size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s) {
        while (n--) {
            *d++ = *s++;
        }
    } else {
        d += n;
        s += n;
        while (n--) {
            *--d = *--s;
        }
    }
    return dst;
}

int memcmp(const void *a, const void *b, oa_size_t n) {
    const unsigned char *x = (const unsigned char *)a;
    const unsigned char *y = (const unsigned char *)b;
    while (n--) {
        if (*x != *y) {
            return (int)*x - (int)*y;
        }
        x++;
        y++;
    }
    return 0;
}
