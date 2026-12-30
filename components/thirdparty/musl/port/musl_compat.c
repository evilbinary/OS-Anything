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
#include <stddef.h>
#include <stdint.h>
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

__attribute__((__weak__)) int pthread_cancel(pthread_t thread) {
    (void)thread;
    return ENOSYS;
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
        return 1000;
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
    (void)pathname;
    (void)size;
    return 0;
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
    g_oa_main_dtv[0] = 0;
    g_oa_main_tls.pt.dtv = g_oa_main_dtv;
    (void)__init_tp(&g_oa_main_tls.pt);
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

int __set_thread_area(void *p) {
    __asm__ volatile("msr tpidr_el0, %0" : : "r"(p));
    return 0;
}

int __clone(int (*func)(void *), void *stack, int flags, void *arg, ...) {
    (void)flags;
    va_list ap;
    va_start(ap, arg);
    int *ptid = va_arg(ap, int *);
    void *tls = va_arg(ap, void *);
    int *ctid = va_arg(ap, int *);
    (void)ctid;
    va_end(ap);
    long tid = oa_clone(OA_CLONE_DETACHED, (void (*)(void *))func, arg,
                        stack, (unsigned long)tls);
    if (tid <= 0) {
        return tid < 0 ? (int)tid : -11;
    }
    if (ptid) {
        *ptid = (int)tid;
    }
    return (int)tid;
}

unsigned char __oa_unmapself_stack[1024] __attribute__((aligned(16)));

void __unmapself_finish(void *base, unsigned long size)
    __attribute__((noreturn, visibility("hidden")));
void __oa_musl_clear_child_tid(void) {
    __thread_list_lock = 0;
}

void __unmapself_finish(void *base, unsigned long size) {
    (void)oa_munmap(base, size);
    __oa_musl_clear_child_tid();
    for (;;) {
        (void)oa_exit(0);
    }
}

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
