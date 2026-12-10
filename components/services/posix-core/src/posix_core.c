/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "posix.h"
#include "syscall.h"
#include "process.h"
#include "aspace.h"
#include "pmm.h"
#include "serial.h"
#include "cpu.h"
#include "vfs.h"

#define SYS_WRITE 1
#define SYS_OPEN 3
#define SYS_READ 4
#define SYS_CLOSE 5
#define SYS_MMAP 9
#define SYS_GETPID 39
#define SYS_EXIT 60

static unsigned long g_mmap_next = 0x48600000UL;

static long posix_open(long path, long flags, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return vfs_open((const char *)path, (int)flags);
}

static long posix_read(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    return vfs_read((int)fd, (void *)buf, (unsigned long)len);
}

static long posix_close(long fd, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return vfs_close((int)fd);
}

static long posix_write(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)fd;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf) {
        return -22;
    }
    serial_puts((const char *)buf);
    return len;
}

static long posix_mmap(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    void *page = pmm_alloc();
    if (!page) {
        return -1;
    }
    unsigned long va = g_mmap_next;
    g_mmap_next += 4096;
    if (aspace_map(aspace_current(), va, (unsigned long)page, 4096, 0) != 0) {
        pmm_free(page);
        return -1;
    }
    return (long)va;
}

static long posix_getpid(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return process_current();
}

static long posix_exit(long status, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    int next = process_next_runnable(pid);

    serial_puts("[pid ");
    serial_putu((unsigned long long)pid);
    serial_puts("] exit code ");
    serial_putu((unsigned long long)status);
    serial_putc('\n');
    process_exit(pid, (int)status);

    if (next > 0) {
        process_set_current(next);
        aspace_switch(process_aspace(next));
        syscall_set_switch_frame(process_frame(next));
        return 0;
    }

    serial_puts("[oa] all processes exited\n");
    for (int p = 1; p < 8; p++) {
        int code = process_exit_code(p);
        if (code >= 0) {
            serial_puts("[pid ");
            serial_putu((unsigned long long)p);
            serial_puts("] code ");
            serial_putu((unsigned long long)code);
            serial_putc('\n');
        }
    }
    cpu_halt();
}

int posix_init(void) {
    vfs_init();
    syscall_register(SYS_WRITE, posix_write);
    syscall_register(SYS_OPEN, posix_open);
    syscall_register(SYS_READ, posix_read);
    syscall_register(SYS_CLOSE, posix_close);
    syscall_register(SYS_MMAP, posix_mmap);
    syscall_register(SYS_GETPID, posix_getpid);
    syscall_register(SYS_EXIT, posix_exit);
    return 0;
}
