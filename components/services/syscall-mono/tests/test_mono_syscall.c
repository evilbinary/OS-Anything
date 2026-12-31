/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for syscall-mono core dispatch and built-in handlers.
 */

#include <stdio.h>

#include "mono_syscall.h"
#include "process_mt.h"
#include "signal_mt.h"
#include "thread.h"
#include "futex.h"
#include "timer.h"
#include "usercopy.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

/* ---- stubs for process-mt / thread / timer / serial --------------------- */
static process_mt_pid_t g_pid = 7;
static process_mt_tid_t g_tid = 11;
static unsigned long long g_ticks = 1234;
static int g_exited_tid;
static int g_exit_code;
static process_mt_pid_t g_exit_group_pid;
static int g_exit_group_code;
static unsigned long g_tls;
static int g_tls_tid;
static int g_removed_tid = -1;
static int g_removed_pid = -1;

static process_mt_tid_t g_new_tid = 20;
static process_mt_entry_t g_new_entry;
static void *g_new_arg;
static void *g_new_stack;
static unsigned int g_new_flags;
static void *g_futex_uaddr;
static unsigned int g_futex_value;
static int g_futex_count;
static int g_futex_wait_result;
static int g_futex_wake_result = 1;
static unsigned long long g_futex_deadline;

static unsigned long g_written_len;
static unsigned int g_thread_flags = OA_THREAD_FLAG_KERNEL;
static int g_user_range_ok = 1;
static int g_copy_from_result;
static unsigned int g_user_word;
static unsigned long g_copy_calls;
static unsigned long g_copy_len;

process_mt_pid_t process_mt_current(void) {
    return g_pid;
}

int process_mt_info(process_mt_pid_t pid, process_mt_info_t *info) {
    if (!info || pid != g_pid) {
        return -22;
    }
    info->pid = pid;
    info->parent = 3;
    return 0;
}

process_mt_tid_t process_mt_thread_current(void) {
    return g_tid;
}

oa_tid_t thread_current(void) {
    return (oa_tid_t)g_tid;
}

void *thread_frame(oa_tid_t tid) {
    (void)tid;
    return 0;
}

int thread_info(oa_tid_t tid, oa_thread_info_t *info) {
    if (!info || tid != (oa_tid_t)g_tid) {
        return OA_THREAD_EINVAL;
    }
    info->tid = tid;
    info->tgid = (int)g_pid;
    info->state = OA_THREAD_STATE_RUNNABLE;
    info->cpu = 0;
    info->exit_code = 0;
    info->flags = g_thread_flags;
    info->detached = 0;
    info->tls = 0;
    info->name[0] = 0;
    return OA_THREAD_OK;
}

int user_range_ok(const void *ptr, unsigned long len) {
    (void)ptr;
    (void)len;
    return g_user_range_ok;
}

int copy_from_user(void *dst, const void *src, unsigned long len) {
    (void)src;
    g_copy_calls++;
    g_copy_len = len;
    if (g_copy_from_result != 0) {
        return g_copy_from_result;
    }
    unsigned char *out = (unsigned char *)dst;
    if (len == sizeof(unsigned int)) {
        for (unsigned long i = 0; i < len; i++) {
            out[i] = (unsigned char)(g_user_word >> (i * 8));
        }
        return 0;
    }
    for (unsigned long i = 0; i < len; i++) {
        out[i] = (unsigned char)('a' + (i % 26));
    }
    return 0;
}

int process_mt_thread_exit(process_mt_tid_t tid, int code) {
    g_exited_tid = tid;
    g_exit_code = code;
    return 0;
}

int process_mt_exit(process_mt_pid_t pid, int code) {
    g_exit_group_pid = pid;
    g_exit_group_code = code;
    return 0;
}

int process_mt_thread_set_tls(process_mt_tid_t tid, unsigned long tls) {
    g_tls_tid = tid;
    g_tls = tls;
    return 0;
}

int signal_mt_init(void) {
    return 0;
}

int signal_mt_process_create(signal_mt_pid_t pid) {
    (void)pid;
    return 0;
}

int signal_mt_process_fork(signal_mt_pid_t parent_pid,
                           signal_mt_pid_t child_pid) {
    (void)parent_pid;
    (void)child_pid;
    return 0;
}

int signal_mt_process_remove(signal_mt_pid_t pid) {
    (void)pid;
    return 0;
}

int signal_mt_process_send_info(signal_mt_pid_t pid, int sig, int sender,
                                int code, long long value) {
    (void)pid;
    (void)sig;
    (void)sender;
    (void)code;
    (void)value;
    return 0;
}

int signal_mt_thread_copy(signal_mt_tid_t from_tid, signal_mt_tid_t to_tid) {
    (void)from_tid;
    (void)to_tid;
    return 0;
}

int signal_mt_thread_clear(signal_mt_tid_t tid) {
    (void)tid;
    return 0;
}

process_mt_tid_t process_mt_thread_create_user(process_mt_pid_t pid,
                                               process_mt_entry_t entry,
                                               void *arg,
                                               void *user_stack_top,
                                               unsigned int flags) {
    (void)pid;
    g_new_entry = entry;
    g_new_arg = arg;
    g_new_stack = user_stack_top;
    g_new_flags = flags;
    return g_new_tid;
}

void cpu_poweroff(void) {
}

void mono_posix_prepare_call(void) {
}

void mono_posix_timer_adjust_clock(long long delta_ms) {
    (void)delta_ms;
}

int copy_to_user(void *dst, const void *src, unsigned long len) {
    (void)dst;
    (void)src;
    (void)len;
    return 0;
}

int futex_wait(void *uaddr, unsigned int expected) {
    g_futex_uaddr = uaddr;
    g_futex_value = expected;
    return g_futex_wait_result;
}

int futex_wait_until(void *uaddr, unsigned int expected,
                     unsigned long long deadline_ticks) {
    g_futex_uaddr = uaddr;
    g_futex_value = expected;
    g_futex_deadline = deadline_ticks;
    return g_futex_wait_result;
}

int futex_wake(void *uaddr, int count) {
    g_futex_uaddr = uaddr;
    g_futex_count = count;
    return g_futex_wake_result;
}

int futex_wait_priv(void *uaddr, unsigned int expected, int priv) {
    (void)priv;
    return futex_wait(uaddr, expected);
}

int futex_wait_until_priv(void *uaddr, unsigned int expected,
                          unsigned long long deadline_ticks, int priv) {
    (void)priv;
    return futex_wait_until(uaddr, expected, deadline_ticks);
}

int futex_wake_priv(void *uaddr, int count, int priv) {
    (void)priv;
    return futex_wake(uaddr, count);
}

int futex_init(void) {
    return 0;
}

int futex_wake_expired(unsigned long long now_ticks) {
    (void)now_ticks;
    return 0;
}

int futex_remove_tid(int tid) {
    g_removed_tid = tid;
    return 0;
}

int futex_remove_pid(int pid) {
    g_removed_pid = pid;
    return 0;
}

int timer_add_handler(oa_timer_handler_t handler, void *arg) {
    (void)handler;
    (void)arg;
    return 0;
}

int process_mt_add_cleanup_hook(process_mt_cleanup_hook_t fn) {
    (void)fn;
    return 0;
}

int process_mt_add_lifecycle_hook(process_mt_lifecycle_hook_t fn) {
    (void)fn;
    return 0;
}

unsigned long process_mt_thread_tls(process_mt_tid_t tid) {
    (void)tid;
    return g_tls;
}

unsigned long long timer_ticks(void) {
    return g_ticks;
}

unsigned int timer_freq(void) {
    return 4;
}

void serial_write(const char *s, unsigned long len) {
    (void)s;
    g_written_len = len;
}

static long custom_handler(long a0, long a1, long a2,
                           long a3, long a4, long a5) {
    return a0 + a1 + a2 + a3 + a4 + a5;
}

int main(void) {
    CHECK(mono_syscall_init() == 0);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                1, 5, 0, 0, 0) == 5);
    CHECK(g_written_len == 5);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 2,
                                1, 1, 0, 0, 0) == 1);
    CHECK(g_written_len == 1);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 3,
                                1, 1, 0, 0, 0) == -22);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                0, 1, 0, 0, 0) == -22);

    /* User-mode write copies through usercopy instead of dereferencing. */
    g_thread_flags = OA_THREAD_FLAG_USER;
    g_user_range_ok = 1;
    g_copy_from_result = 0;
    g_copy_calls = 0;
    g_written_len = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                0x48500000, 5, 0, 0, 0) == 5);
    CHECK(g_written_len == 5);
    CHECK(g_copy_calls == 1);
    CHECK(g_copy_len == 5);
    g_user_range_ok = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                0x48500000, 5, 0, 0, 0) == -14);
    g_user_range_ok = 1;
    g_copy_from_result = -14;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_WRITE, 1,
                                0x48500000, 5, 0, 0, 0) == -14);
    g_copy_from_result = 0;
    g_thread_flags = OA_THREAD_FLAG_KERNEL;

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_TICKS, 0, 0, 0, 0, 0, 0) ==
          1234);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GETPID, 0, 0, 0, 0, 0, 0) ==
          7);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GETPPID, 0, 0, 0, 0, 0, 0) ==
          3);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GETTID, 0, 0, 0, 0, 0, 0) ==
          11);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_SET_TLS, 0x9000, 0, 0, 0, 0,
                                0) == 0);
    CHECK(g_tls == 0x9000UL);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GET_TLS, 0, 0, 0, 0, 0, 0) ==
          (long)0x9000);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_GET_TLS, 0, 0, 0, 0, 0, 0) ==
          (long)0x9000);

    CHECK(mono_syscall_dispatch(OA_MONO_SYS_EXIT, 42, 0, 0, 0, 0, 0) == 0);
    CHECK(g_exited_tid == 11);
    CHECK(g_exit_code == 42);
    CHECK(g_removed_tid == 11);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_EXIT_GROUP, 43, 0, 0, 0, 0,
                                0) == 0);
    CHECK(g_exit_group_pid == 7);
    CHECK(g_exit_group_code == 43);
    CHECK(g_removed_pid == 7);

    /* clone syscall -> process-mt thread create + TLS. */
    g_tls_tid = 0;
    g_tls = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 1, 2, 0, 0x1000,
                                0x777, 0) == 20);
    CHECK((unsigned long)g_new_entry == 2UL);
    CHECK(g_new_arg == 0);
    CHECK((unsigned long)g_new_stack == 0x1000UL);
    CHECK(g_new_flags == 1u);
    CHECK(g_tls_tid == 20);
    CHECK(g_tls == 0x777UL);
    g_pid = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 0, 2, 0, 0x1000,
                                0, 0) == -22);
    g_pid = 7;

    /* futex syscall -> futex_wait/futex_wake. */
    g_futex_wait_result = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x2000, 5, 0, 0, 0) == 0);
    CHECK((unsigned long)g_futex_uaddr == 0x2000UL);
    CHECK(g_futex_value == 5u);
    g_futex_wait_result = -11;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x2000, 6, 0, 0, 0) == -11);
    g_futex_wake_result = 2;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAKE,
                                0x2000, 2, 0, 0, 0) == 2);
    CHECK(g_futex_count == 2);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, 99,
                                0x2000, 2, 0, 0, 0) == -22);

    /* Timed futex wait converts ms to timer ticks and sets a deadline. */
    g_futex_deadline = 0;
    g_futex_wait_result = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX,
                                OA_MONO_FUTEX_WAIT_TIMEOUT,
                                0x2000, 5, 500, 0, 0) == 0);
    CHECK((unsigned long)g_futex_uaddr == 0x2000UL);
    CHECK(g_futex_value == 5u);
    CHECK(g_futex_deadline == 1236ULL);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX,
                                OA_MONO_FUTEX_WAIT_TIMEOUT,
                                0x2000, 5, 0, 0, 0) == -22);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX,
                                OA_MONO_FUTEX_WAIT_TIMEOUT,
                                0x2000, 5, -1, 0, 0) == -22);

    /* User-mode futex validates range/alignment and compares via usercopy. */
    g_thread_flags = OA_THREAD_FLAG_USER;
    g_user_range_ok = 1;
    g_user_word = 5;
    g_futex_uaddr = 0;
    g_futex_wait_result = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x48500000, 5, 0, 0, 0) == 0);
    CHECK((unsigned long)g_futex_uaddr == 0x48500000UL);
    CHECK(g_futex_value == 5u);
    g_futex_uaddr = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x48500000, 6, 0, 0, 0) == -11);
    CHECK(g_futex_uaddr == 0);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x48500002, 5, 0, 0, 0) == -22);
    g_user_range_ok = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAIT,
                                0x48500000, 5, 0, 0, 0) == -14);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAKE,
                                0x48500000, 1, 0, 0, 0) == -14);
    g_user_range_ok = 1;
    g_futex_wake_result = 1;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_FUTEX, OA_MONO_FUTEX_WAKE,
                                0x48500000, 1, 0, 0, 0) == 1);

    /* User-mode clone requires entry in code range and stack in user range. */
    g_new_tid = 20;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 0, 0x48000000, 0,
                                0x48400000, 0, 0) == 20);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 0, 0x40000000, 0,
                                0x48400000, 0, 0) == -22);
    g_user_range_ok = 0;
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_CLONE, 0, 0x48000000, 0,
                                0x48400000, 0, 0) == -22);
    g_user_range_ok = 1;
    g_thread_flags = OA_THREAD_FLAG_KERNEL;

    CHECK(mono_syscall_dispatch(125, 1, 2, 3, 4, 5, 6) == -38);
    CHECK(mono_syscall_dispatch(OA_MONO_SYSCALL_MAX, 0, 0, 0, 0, 0, 0) ==
          -38);

    CHECK(mono_syscall_register(100, custom_handler) == 0);
    CHECK(mono_syscall_dispatch(100, 1, 2, 3, 4, 5, 6) == 21);
    CHECK(mono_syscall_register(OA_MONO_SYSCALL_MAX, custom_handler) == -22);
    CHECK(mono_syscall_register(100, 0) == -22);

    /* Re-init clears custom handlers and restores built-ins. */
    CHECK(mono_syscall_init() == 0);
    CHECK(mono_syscall_dispatch(100, 1, 2, 3, 4, 5, 6) == -38);
    CHECK(mono_syscall_dispatch(OA_MONO_SYS_TICKS, 0, 0, 0, 0, 0, 0) ==
          1234);

    if (failures) {
        printf("syscall-mono: %d test(s) failed\n", failures);
        return 1;
    }
    printf("syscall-mono: all tests passed\n");
    return 0;
}
