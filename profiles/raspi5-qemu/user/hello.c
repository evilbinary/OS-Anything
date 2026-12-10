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

static void print_num(long value) {
    char buf[24];
    int i = 0;
    if (value < 0) {
        buf[i++] = '-';
        value = -value;
    }
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        buf[i++] = tmp[--n];
    }
    oa_syscall3(1, 1, (long)buf, (long)i);
}

static const char msg_init[] = "[init] waiting for worker\n";
static const char msg_wait_done[] = "[init] worker exit code ";
static const char msg_worker[] = "[worker] exit code 42\n";
static const char msg_hello[] = "hello from posix\n";

void _start(void) {
    long pid = oa_syscall(39, 0);

    if (pid == 1) {
        oa_syscall3(1, 1, (long)msg_init, sizeof(msg_init) - 1);
        long code = oa_syscall(7, 0);
        oa_syscall3(1, 1, (long)msg_wait_done, sizeof(msg_wait_done) - 1);
        print_num(code);
        oa_syscall3(1, 1, (long)"\n", 1);
        oa_syscall(60, 0);
        for (;;) {
        }
    }

    oa_syscall3(1, 1, (long)msg_hello, sizeof(msg_hello) - 1);

    long fd = oa_syscall3(3, (long)"/hello.txt", 0, 0);
    char buf[64];
    long n = oa_syscall3(4, fd, (long)buf, 63);
    if (n > 0) {
        buf[n] = 0;
        oa_syscall3(1, 1, (long)buf, n);
    }
    oa_syscall(5, fd);

    long va = oa_syscall(9, 0);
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

    oa_syscall3(1, 1, (long)msg_worker, sizeof(msg_worker) - 1);
    oa_syscall(60, 42);
    for (;;) {
    }
}
