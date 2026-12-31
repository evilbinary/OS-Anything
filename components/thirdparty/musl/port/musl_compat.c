/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Platform compatibility glue that is not syscall dispatch: minimal symbol
 * shims, sysconf defaults, restore stubs and diagnostic logging for empty
 * syscall emulation cases.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "libuser.h"
#include "libc.h"
#include "pthread_impl.h"
#include "musl_internal.h"

__attribute__((visibility("hidden"))) void __restore(void) {
}

__attribute__((visibility("hidden"))) void __restore_rt(void) {
}

__attribute__((__weak__)) void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--) {
        *d++ = *s++;
    }
    return dst;
}

__attribute__((__weak__)) void *memset(void *dst, int c, size_t n) {
    unsigned char *d = (unsigned char *)dst;
    while (n--) {
        *d++ = (unsigned char)c;
    }
    return dst;
}

__attribute__((__weak__)) int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

int getpagesize(void) {
    return 4096;
}

long sysconf(int name) {
    switch (name) {
#ifdef _SC_PAGESIZE
    case _SC_PAGESIZE:
        return 4096;
#endif
#ifdef _SC_CLK_TCK
    case _SC_CLK_TCK:
        return 100;
#endif
#ifdef _SC_NPROCESSORS_ONLN
    case _SC_NPROCESSORS_ONLN:
#endif
#ifdef _SC_NPROCESSORS_CONF
    case _SC_NPROCESSORS_CONF:
#endif
        return 1;
#ifdef _SC_OPEN_MAX
    case _SC_OPEN_MAX:
        return 64;
#endif
#ifdef _SC_ARG_MAX
    case _SC_ARG_MAX:
        return 4096;
#endif
#ifdef _SC_AVPHYS_PAGES
    case _SC_AVPHYS_PAGES:
        return 16384;
#endif
#ifdef _SC_PHYS_PAGES
    case _SC_PHYS_PAGES:
        return 65536;
#endif
#ifdef _SC_MONOTONIC_CLOCK
    case _SC_MONOTONIC_CLOCK:
        return 200809L;
#endif
#ifdef _SC_CPUTIME
    case _SC_CPUTIME:
        return 200809L;
#endif
#ifdef _SC_THREAD_CPUTIME
    case _SC_THREAD_CPUTIME:
        return 200809L;
#endif
#ifdef _SC_TIMERS
    case _SC_TIMERS:
        return 200809L;
#endif
#ifdef _SC_REALTIME_SIGNALS
    case _SC_REALTIME_SIGNALS:
        return 200809L;
#endif
#ifdef _SC_MESSAGE_PASSING
    case _SC_MESSAGE_PASSING:
        return 200809L;
#endif
#ifdef _SC_SEMAPHORES
    case _SC_SEMAPHORES:
        return 200809L;
#endif
#ifdef _SC_SHARED_MEMORY_OBJECTS
    case _SC_SHARED_MEMORY_OBJECTS:
        return 200809L;
#endif
#ifdef _SC_MQ_OPEN_MAX
    case _SC_MQ_OPEN_MAX:
        return 8;
#endif
#ifdef _SC_MQ_PRIO_MAX
    case _SC_MQ_PRIO_MAX:
        return 32768;
#endif
#ifdef _SC_ASYNCHRONOUS_IO
    case _SC_ASYNCHRONOUS_IO:
        return 200112L;
#endif
#ifdef _SC_PRIORITIZED_IO
    case _SC_PRIORITIZED_IO:
        return 200112L;
#endif
#ifdef _SC_THREAD_PROCESS_SHARED
    case _SC_THREAD_PROCESS_SHARED:
        return 200809L;
#endif
#ifdef _SC_CLOCK_SELECTION
    case _SC_CLOCK_SELECTION:
        return 200809L;
#endif
#ifdef _SC_MAPPED_FILES
    case _SC_MAPPED_FILES:
        return 200809L;
#endif
#ifdef _SC_THREAD_STACK_MIN
    case _SC_THREAD_STACK_MIN:
        return 16384;
#endif
#ifdef _SC_PRIORITY_SCHEDULING
    case _SC_PRIORITY_SCHEDULING:
        return 200809L;
#endif
#ifdef _SC_THREAD_PRIORITY_SCHEDULING
    case _SC_THREAD_PRIORITY_SCHEDULING:
        return 200809L;
#endif
#ifdef _SC_THREAD_ATTR_STACKSIZE
    case _SC_THREAD_ATTR_STACKSIZE:
        return 200809L;
#endif
#ifdef _SC_THREAD_ATTR_STACKADDR
    case _SC_THREAD_ATTR_STACKADDR:
        return 200809L;
#endif
#ifdef _SC_SEM_NSEMS_MAX
    case _SC_SEM_NSEMS_MAX:
        return 256;
#endif
#ifdef _SC_SIGQUEUE_MAX
    case _SC_SIGQUEUE_MAX:
        return 128;
#endif
#ifdef _SC_MEMLOCK
    case _SC_MEMLOCK:
        return 200809L;
#endif
#ifdef _SC_TIMER_MAX
    case _SC_TIMER_MAX:
        return 32;
#endif
#ifdef _SC_VERSION
    case _SC_VERSION:
        return 200809L;
#endif
    default:
        errno = EINVAL;
        return -1;
    }
}

int faccessat(int fd, const char *path, int mode, int flags) {
    (void)mode;
    if (flags != 0) {
        errno = EINVAL;
        return -1;
    }
    if (fd != AT_FDCWD && path && path[0] != '/') {
        errno = ENOTSUP;
        return -1;
    }
    if (!path) {
        errno = EFAULT;
        return -1;
    }
    oa_stat_t st;
    long rc = oa_stat(path, &st);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

void __oa_musl_syscall_stub(const char *name, long nr, long a0, long a1,
                            long a2, long a3, long a4, long a5) {
    oa_puts("[musl] stub ");
    oa_puts(name ? name : "?");
    oa_puts(" nr=");
    oa_put_num(nr);
    oa_puts(" a0=");
    oa_put_num(a0);
    oa_puts(" a1=");
    oa_put_num(a1);
    oa_puts(" a2=");
    oa_put_num(a2);
    oa_puts(" a3=");
    oa_put_num(a3);
    oa_puts(" a4=");
    oa_put_num(a4);
    oa_puts(" a5=");
    oa_put_num(a5);
    oa_puts("\n");
}

const unsigned char *__map_file(const char *pathname, size_t *size) {
    if (!pathname || !size) {
        return 0;
    }
    int fd = open(pathname, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return 0;
    }
    struct stat st;
    if (fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        close(fd);
        return 0;
    }
    void *map = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) {
        return 0;
    }
    *size = (size_t)st.st_size;
    return (const unsigned char *)map;
}


extern int __init_tp(void *);
extern void *__pthread_tsd_main[];
extern volatile int __thread_list_lock;

static struct {
    char c;
    struct pthread pt;
    unsigned char tls_space[1024] __attribute__((aligned(16)));
} g_oa_main_tls __attribute__((aligned(16)));

/* Minimal initial DTV (module count 0) so the dynamic linker can install
 * TLS modules at dlopen() time via install_new_tls(). */
static uintptr_t g_oa_main_dtv[1];
static size_t g_oa_auxv[2];

extern char **__environ;

extern void (*__preinit_array_start[])(void) __attribute__((__weak__));
extern void (*__preinit_array_end[])(void) __attribute__((__weak__));
extern void (*__init_array_start[])(void) __attribute__((__weak__));
extern void (*__init_array_end[])(void) __attribute__((__weak__));

static void oa_run_init_array(void) {
    if (__preinit_array_start && __preinit_array_end) {
        for (void (**p)(void) = __preinit_array_start;
             p < __preinit_array_end; p++) {
            if (*p) {
                (*p)();
            }
        }
    }
    if (__init_array_start && __init_array_end) {
        for (void (**p)(void) = __init_array_start; p < __init_array_end;
             p++) {
            if (*p) {
                (*p)();
            }
        }
    }
}

void __oa_musl_init(long argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    __environ = envp;
    libc.page_size = 4096;
    libc.can_do_threads = 0;
    libc.threaded = 0;
    libc.need_locks = 0;
    libc.threads_minus_1 = 0;
    libc.tls_cnt = 0;
    libc.tls_head = 0;
    libc.tls_align = 16;
    libc.tls_size = sizeof(g_oa_main_tls) - sizeof(struct pthread);
    g_oa_auxv[0] = 0;
    g_oa_auxv[1] = 0;
    libc.auxv = g_oa_auxv;
    g_oa_main_dtv[0] = 0;
    g_oa_main_tls.pt.dtv = g_oa_main_dtv;
    (void)__init_tp(&g_oa_main_tls.pt);
    extern void oa_sig_async_trampoline(void);
    oa_sig_register_trampoline((unsigned long)&oa_sig_async_trampoline);
    g_oa_main_tls.pt.tsd = (void **)__pthread_tsd_main;
    (void)oa_set_tls((unsigned long)TP_ADJ(&g_oa_main_tls.pt));
    if (oa_exec_restore_pending() > 0) {
        musl_exec_restore();
    }
    oa_run_init_array();
}

unsigned long __oa_musl_tcb_size(void) {
    return (unsigned long)sizeof(struct pthread);
}

/* Re-bind the main thread to an application-provided TCB so platforms with
 * their own static TLS layout (for example the Rust NSH runtime) can share
 * one thread pointer with musl's errno and pthread state.  Thread creation
 * stays disabled because the running application remains single-threaded. */
int __oa_musl_bind_main_tls(void *tcb) {
    if (!tcb) {
        return -1;
    }
    if (__init_tp(tcb) < 0) {
        return -1;
    }
    struct pthread *td = (struct pthread *)tcb;
    td->tsd = (void **)__pthread_tsd_main;
    libc.can_do_threads = 0;
    libc.threaded = 0;
    libc.need_locks = 0;
    libc.threads_minus_1 = 0;
    return 0;
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__wasm32__)
uintptr_t __oa_musl_tp;

int __set_thread_area(void *p) {
    __oa_musl_tp = (uintptr_t)p;
    return 0;
}
#else
int __set_thread_area(void *p) {
    __asm__ volatile("msr tpidr_el0, %0" : : "r"(p));
    return 0;
}
#endif

int __clone(int (*func)(void *), void *stack, int flags, void *arg, ...) {
    (void)flags;
    va_list ap;
    va_start(ap, arg);
    int *ptid = va_arg(ap, int *);
    void *tls = va_arg(ap, void *);
    int *ctid = va_arg(ap, int *);
    (void)ctid;
    va_end(ap);
    long tid = oa_clone_tid(OA_CLONE_DETACHED, (void (*)(void *))func, arg,
                            stack, (unsigned long)tls, ptid);
    if (tid <= 0) {
        return tid < 0 ? (int)tid : -11;
    }
    if (ptid && *ptid == 0) {
        *ptid = (int)tid;
    }
    __oa_musl_thread_register((int)tid);
    return (int)tid;
}

unsigned char __oa_unmapself_stack[1024] __attribute__((aligned(16)));

void __unmapself_finish(void *base, unsigned long size)
    __attribute__((noreturn, visibility("hidden")));
void __oa_musl_clear_child_tid(void) {
    __thread_list_lock = 0;
    (void)oa_futex_wake((void *)&__thread_list_lock, 1, 1);
}

void __unmapself_finish(void *base, unsigned long size) {
    /* Keep the top page (TCB) mapped so stale pthread_t checks can
     * report EINVAL instead of faulting on unmapped memory. */
    if (size > 4096UL) {
        (void)oa_munmap(base, size - 4096UL);
    }
    __oa_musl_clear_child_tid();
    for (;;) {
        (void)oa_exit(0);
    }
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__wasm32__)
void __unmapself(void *base, size_t size) {
    (void)base;
    (void)size;
    __oa_musl_clear_child_tid();
    for (;;) {
        (void)oa_exit(0);
    }
}

extern void oa_sig_async_dispatch(void);

void oa_sig_async_trampoline(void) {
    oa_sig_async_dispatch();
}
#else
__asm__(
    ".text\n"
    ".global __unmapself\n"
    ".hidden __unmapself\n"
    ".type __unmapself,%function\n"
    "__unmapself:\n"
    "    adrp x2, __oa_unmapself_stack\n"
    "    add x2, x2, :lo12:__oa_unmapself_stack\n"
    "    add x2, x2, #1024\n"
    "    and x2, x2, #-16\n"
    "    mov sp, x2\n"
    "    b __unmapself_finish\n"
);

extern void oa_sig_async_dispatch(void);

__asm__(
    ".text\n"
    ".global oa_sig_async_trampoline\n"
    ".type oa_sig_async_trampoline,%function\n"
    "oa_sig_async_trampoline:\n"
    "    sub sp, sp, #176\n"
    "    stp x0, x1, [sp, #0]\n"
    "    stp x2, x3, [sp, #16]\n"
    "    stp x4, x5, [sp, #32]\n"
    "    stp x6, x7, [sp, #48]\n"
    "    stp x8, x9, [sp, #64]\n"
    "    stp x10, x11, [sp, #80]\n"
    "    stp x12, x13, [sp, #96]\n"
    "    stp x14, x15, [sp, #112]\n"
    "    stp x16, x17, [sp, #128]\n"
    "    stp x18, x29, [sp, #144]\n"
    "    str x30, [sp, #160]\n"
    "    bl oa_sig_async_dispatch\n"
    "    ldr x30, [sp, #160]\n"
    "    ldp x18, x29, [sp, #144]\n"
    "    ldp x16, x17, [sp, #128]\n"
    "    ldp x14, x15, [sp, #112]\n"
    "    ldp x12, x13, [sp, #96]\n"
    "    ldp x10, x11, [sp, #80]\n"
    "    ldp x8, x9, [sp, #64]\n"
    "    ldp x6, x7, [sp, #48]\n"
    "    ldp x4, x5, [sp, #32]\n"
    "    ldp x2, x3, [sp, #16]\n"
    "    ldp x0, x1, [sp, #0]\n"
    "    add sp, sp, #176\n"
    "    mov x0, #106\n"
    "    mov x1, #0\n"
    "    svc #0\n"
    "    b .\n"
    ".size oa_sig_async_trampoline, .-oa_sig_async_trampoline\n"
);
#endif
