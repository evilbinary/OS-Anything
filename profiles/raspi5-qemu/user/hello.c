/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

static long oa_syscall(long nr, long arg) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = arg;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1) : "memory");
    return x0;
}

void _start(void) {
    long va = oa_syscall(4, 0);
    long pid = oa_syscall(5, 0);
    if (va > 0) {
        *(volatile unsigned long *)va = 0xA000UL + (unsigned long)pid;
    }

    unsigned long last = 0;
    for (int i = 0; i < 4; i++) {
        unsigned long tick;
        do {
            tick = (unsigned long)oa_syscall(6, 0);
        } while (tick == last);
        last = tick;
        oa_syscall(2, va);
    }

    oa_syscall(1, 0);
    for (;;) {
    }
}
