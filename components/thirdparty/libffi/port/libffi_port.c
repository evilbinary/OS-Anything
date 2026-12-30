/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * libffi identity marker plus the compiler-rt cache flush helper expected by
 * the AArch64 FFI closure path.
 */

const char *oa_ffi_version(void) {
    return "3.8.0";
}

void __clear_cache(void *start, void *end) {
#if defined(__aarch64__)
    unsigned long begin = (unsigned long)start & ~63UL;
    unsigned long limit = (unsigned long)end;
    unsigned long addr;
    for (addr = begin; addr < limit; addr += 64UL) {
        __asm__ volatile("dc cvau, %0" : : "r"(addr) : "memory");
    }
    __asm__ volatile("dsb ish" : : : "memory");
    for (addr = begin; addr < limit; addr += 64UL) {
        __asm__ volatile("ic ivau, %0" : : "r"(addr) : "memory");
    }
    __asm__ volatile("dsb ish\n\tisb" : : : "memory");
#else
    (void)start;
    (void)end;
#endif
}
