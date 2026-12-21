/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Monolithic core syscall handlers.  The table is owned by this component;
 * a POSIX personality can register additional handlers on top later.
 */

#include "mono_syscall.h"
#include "process_mt.h"
#include "thread.h"
#include "futex.h"
#include "timer.h"
#include "serial.h"

#define OA_MONO_ENOSYS (-38)
#define OA_MONO_EINVAL (-22)

static mono_syscall_fn g_table[OA_MONO_SYSCALL_MAX];

static const char *mono_syscall_ptr(long value) {
    union {
        unsigned long long raw;
        const char *ptr;
    } u;
    u.raw = (unsigned long long)(unsigned long)value;
    return u.ptr;
}

static void *mono_syscall_uptr(long value) {
    union {
        unsigned long long raw;
        void *ptr;
    } u;
    u.raw = (unsigned long long)(unsigned long)value;
    return u.ptr;
}

static process_mt_entry_t mono_syscall_entry(long value) {
    union {
        unsigned long long raw;
        process_mt_entry_t ptr;
    } u;
    u.raw = (unsigned long long)(unsigned long)value;
    return u.ptr;
}

static long mono_sys_write(long fd, long buf, long len,
                           long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if ((fd != 1 && fd != 2) || !buf || len < 0 || len > 4096) {
        return OA_MONO_EINVAL;
    }
    serial_write(mono_syscall_ptr(buf), (unsigned long)len);
    return len;
}

static long mono_sys_ticks(long unused, long a1, long a2,
                           long a3, long a4, long a5) {
    (void)unused;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)timer_ticks();
}

static long mono_sys_getpid(long a0, long a1, long a2,
                            long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_current();
}

static long mono_sys_gettid(long a0, long a1, long a2,
                            long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_thread_current();
}

static long mono_sys_exit(long code, long a1, long a2,
                          long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    process_mt_tid_t tid = process_mt_thread_current();
    (void)futex_remove_tid((int)tid);
    (void)process_mt_thread_exit(tid, (int)code);
    return 0;
}

static long mono_sys_exit_group(long code, long a1, long a2,
                                long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    process_mt_pid_t pid = process_mt_current();
    (void)futex_remove_pid((int)pid);
    (void)process_mt_exit(pid, (int)code);
    return 0;
}

static long mono_sys_set_tls(long tls, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    process_mt_tid_t tid = process_mt_thread_current();
    return (long)process_mt_thread_set_tls(tid, (unsigned long)tls);
}

static long mono_sys_get_tls(long a0, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    process_mt_tid_t tid = process_mt_thread_current();
    return (long)process_mt_thread_tls(tid);
}

static long mono_sys_clone(long flags, long entry, long arg,
                           long stack_top, long tls, long a5) {
    (void)a5;
    process_mt_pid_t pid = process_mt_current();
    if (pid <= 0 || !entry || !stack_top) {
        return OA_MONO_EINVAL;
    }
    process_mt_tid_t tid = process_mt_thread_create_user(
        pid, mono_syscall_entry(entry), mono_syscall_uptr(arg),
        mono_syscall_uptr(stack_top), (unsigned int)flags);
    if (tid <= 0) {
        return (long)tid;
    }
    if (tls != 0 &&
        process_mt_thread_set_tls(tid, (unsigned long)tls) != 0) {
        return OA_MONO_EINVAL;
    }
    return (long)tid;
}

static long mono_sys_futex(long op, long uaddr, long value,
                           long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (op == OA_MONO_FUTEX_WAIT) {
        return (long)futex_wait(mono_syscall_uptr(uaddr),
                                (unsigned int)value);
    }
    if (op == OA_MONO_FUTEX_WAKE) {
        return (long)futex_wake(mono_syscall_uptr(uaddr), (int)value);
    }
    return OA_MONO_EINVAL;
}

int mono_syscall_init(void) {
    for (int i = 0; i < OA_MONO_SYSCALL_MAX; i++) {
        g_table[i] = 0;
    }
    if (mono_syscall_register(OA_MONO_SYS_WRITE, mono_sys_write) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TICKS, mono_sys_ticks) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETPID, mono_sys_getpid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_EXIT, mono_sys_exit) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETTID, mono_sys_gettid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_EXIT_GROUP,
                              mono_sys_exit_group) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SET_TLS, mono_sys_set_tls) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GET_TLS, mono_sys_get_tls) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CLONE, mono_sys_clone) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FUTEX, mono_sys_futex) != 0) {
        return OA_MONO_EINVAL;
    }
    return 0;
}

int mono_syscall_register(unsigned int nr, mono_syscall_fn fn) {
    if (nr >= OA_MONO_SYSCALL_MAX || !fn) {
        return OA_MONO_EINVAL;
    }
    g_table[nr] = fn;
    return 0;
}

long mono_syscall_dispatch(unsigned int nr,
                           long a0, long a1, long a2,
                           long a3, long a4, long a5) {
    if (nr >= OA_MONO_SYSCALL_MAX || !g_table[nr]) {
        return OA_MONO_ENOSYS;
    }
    return g_table[nr](a0, a1, a2, a3, a4, a5);
}
