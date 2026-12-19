#if defined(__arm__) && !defined(__aarch64__)
/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARM EABI compiler helper aliases for freestanding ARMv5 firmware.
 */

#include "string.h"

void __aeabi_memclr(void *dest, unsigned long n) {
    memset(dest, 0, n);
}

void __aeabi_memclr4(void *dest, unsigned long n) {
    memset(dest, 0, n);
}

void __aeabi_memclr8(void *dest, unsigned long n) {
    memset(dest, 0, n);
}

void __aeabi_memcpy(void *dest, const void *src, unsigned long n) {
    memcpy(dest, src, n);
}

void __aeabi_memcpy4(void *dest, const void *src, unsigned long n) {
    memcpy(dest, src, n);
}

void __aeabi_memcpy8(void *dest, const void *src, unsigned long n) {
    memcpy(dest, src, n);
}

void __aeabi_memmove(void *dest, const void *src, unsigned long n) {
    memmove(dest, src, n);
}

void __aeabi_memmove4(void *dest, const void *src, unsigned long n) {
    memmove(dest, src, n);
}

void __aeabi_memmove8(void *dest, const void *src, unsigned long n) {
    memmove(dest, src, n);
}

void __aeabi_memset(void *dest, unsigned long n, int c) {
    memset(dest, c, n);
}

void __aeabi_memset4(void *dest, unsigned long n, int c) {
    memset(dest, c, n);
}

void __aeabi_memset8(void *dest, unsigned long n, int c) {
    memset(dest, c, n);
}

#endif /* __arm__ && !__aarch64__ */
