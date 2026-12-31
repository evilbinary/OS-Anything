/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * musl 1.2.5 syscall entry and dispatch glue.
 *
 * Linux syscall translation is split by subsystem:
 *   musl_sys_fs.c     - files, descriptors, paths, poll/select/epoll
 *   musl_sys_mm.c     - mmap/brk/mremap/madvise
 *   musl_sys_proc.c   - process ids, scheduling, time, rlimit, sysinfo
 *   musl_sys_ipc.c    - System V semaphores, shared memory, message queues
 *   musl_sys_thread.c - signals, futex, thread/TLS syscalls
 * This file owns only the generic syscall entry, errno wrapping, and the
 * top-level dispatch that reports genuinely unimplemented syscalls.
 */

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

/* musl internal global used by oldmalloc and a few other objects. */
struct __libc __libc = {
    .page_size = 4096,
    .need_locks = 0,
};

char *strerror(int e) {
    switch (e) {
#define E(n, s) case n: return (char *)s;
#include "__strerror.h"
#undef E
    default:
        return (char *)"No error information";
    }
}

int strerror_r(int e, char *buf, size_t len) {
    const char *msg = strerror(e);
    size_t need = strlen(msg) + 1;
    if (!buf || len == 0) {
        return ERANGE;
    }
    if (need > len) {
        size_t n = len - 1;
        memcpy(buf, msg, n);
        buf[n] = 0;
        return ERANGE;
    }
    memcpy(buf, msg, need);
    return 0;
}

long __oa_musl_syscall(long nr, long a0, long a1, long a2, long a3,
                       long a4, long a5) {
    long rc = musl_sys_fs(nr, a0, a1, a2, a3, a4, a5);
    if (rc != OA_MUSL_SYSCALL_UNHANDLED) {
        return rc;
    }
    rc = musl_sys_mm(nr, a0, a1, a2, a3, a4, a5);
    if (rc != OA_MUSL_SYSCALL_UNHANDLED) {
        return rc;
    }
    rc = musl_sys_proc(nr, a0, a1, a2, a3, a4, a5);
    if (rc != OA_MUSL_SYSCALL_UNHANDLED) {
        return rc;
    }
    rc = musl_sys_ipc(nr, a0, a1, a2, a3, a4, a5);
    if (rc != OA_MUSL_SYSCALL_UNHANDLED) {
        return rc;
    }
    rc = musl_sys_net(nr, a0, a1, a2, a3, a4, a5);
    if (rc != OA_MUSL_SYSCALL_UNHANDLED) {
        return rc;
    }
    rc = musl_sys_thread(nr, a0, a1, a2, a3, a4, a5);
    if (rc != OA_MUSL_SYSCALL_UNHANDLED) {
        return rc;
    }
    __oa_musl_syscall_stub("unimplemented", nr, a0, a1, a2, a3, a4, a5);
    return -ENOSYS;
}

long __syscall_cp(long n, long a0, long a1, long a2, long a3,
                  long a4, long a5) {
    long c = __oa_musl_cancel_check(n);
    if (c != 0) {
        return c;
    }
    long r = __oa_musl_syscall(n, a0, a1, a2, a3, a4, a5);
    if (r == -EINTR) {
        c = __oa_musl_cancel_check(n);
        if (c != 0) {
            return c;
        }
    }
    return r;
}

long __syscall_ret(unsigned long r) {
    if (r > -4096UL) {
        errno = (int)-r;
        return -1;
    }
    return (long)r;
}

long syscall(long n, ...) {
    va_list ap;
    va_start(ap, n);
    long a0 = va_arg(ap, long);
    long a1 = va_arg(ap, long);
    long a2 = va_arg(ap, long);
    long a3 = va_arg(ap, long);
    long a4 = va_arg(ap, long);
    long a5 = va_arg(ap, long);
    va_end(ap);
    return __syscall_ret((unsigned long)__oa_musl_syscall(
        n, a0, a1, a2, a3, a4, a5));
}
