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

static long oa_syscall3(long nr, long a0, long a1, long a2) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

void _start(void) {
    oa_syscall3(1, 1, (long)"hello from posix\n", 17);

    long fd = oa_syscall3(3, (long)"/hello.txt", 0, 0);
    char buf[64];
    long n = oa_syscall3(4, fd, (long)buf, 63);
    if (n > 0) {
        buf[n] = 0;
        oa_syscall3(1, 1, (long)buf, n);
    }
    oa_syscall(5, fd);

    long va = oa_syscall(9, 0);
    long pid = oa_syscall(39, 0);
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

    if (pid == 1) {
        *(volatile unsigned long *)0x1UL = 0;
    }

    oa_syscall(60, 0);
    for (;;) {
    }
}
