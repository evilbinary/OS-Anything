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
#include "syscall.h"
#include "process_mt.h"
#include "signal_mt.h"
#include "thread.h"
#include "futex.h"
#include "usercopy.h"
#include "user_layout.h"
#include "timer.h"
#include "serial.h"
#include "cpu.h"

void cpu_poweroff(void) __attribute__((weak));

#define OA_MONO_ENOSYS (-38)
#define OA_MONO_EAGAIN (-11)
#define OA_MONO_EFAULT (-14)
#define OA_MONO_EINVAL (-22)

static long long g_mono_clock_offset_ms;

static mono_syscall_fn g_table[OA_MONO_SYSCALL_MAX];
static void *g_dispatch_frame;
static void *g_switch_frame;

void *mono_syscall_current_frame(void) {
    return g_dispatch_frame;
}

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

static int mono_syscall_from_user(void) {
    oa_thread_info_t info;
    oa_tid_t tid = thread_current();
    if (tid <= 0 || thread_info(tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    return (info.flags & OA_THREAD_FLAG_USER) != 0;
}

static int mono_syscall_user_code_ok(unsigned long va) {
    return (va >= OA_USER_CODE_BASE &&
            va < OA_USER_CODE_BASE + OA_USER_REGION_SIZE) ||
           (va >= OA_USER_EXT_CODE_BASE && va < OA_USER_EXT_CODE_MAX);
}

static int mono_syscall_user_stack_ok(unsigned long top) {
    if (top < 16UL) {
        return 0;
    }
    return user_range_ok((const void *)(top - 16UL), 16UL);
}

static long mono_sys_write(long fd, long buf, long len,
                           long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if ((fd != 1 && fd != 2) || !buf || len < 0 || len > 4096) {
        return OA_MONO_EINVAL;
    }
    if (!mono_syscall_from_user()) {
        serial_write(mono_syscall_ptr(buf), (unsigned long)len);
        return len;
    }
    const unsigned char *src = (const unsigned char *)(unsigned long)buf;
    if (!user_range_ok(src, (unsigned long)len)) {
        return OA_MONO_EFAULT;
    }
    unsigned char kbuf[128];
    long done = 0;
    while (done < len) {
        unsigned long chunk = (unsigned long)(len - done);
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }
        if (copy_from_user(kbuf, src + done, chunk) != 0) {
            return OA_MONO_EFAULT;
        }
        serial_write((const char *)kbuf, chunk);
        done += (long)chunk;
    }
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

static long mono_sys_poweroff(long a0, long a1, long a2,
                              long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (cpu_poweroff) {
        cpu_poweroff();
    }
    return 0;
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

static long mono_sys_getppid(long a0, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    process_mt_pid_t pid = process_mt_current();
    if (pid <= 0) {
        return 0;
    }
    process_mt_info_t info;
    if (process_mt_info(pid, &info) != 0) {
        return 0;
    }
    return (long)info.parent;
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

static long mono_sys_clock_offset(long a0, long a1, long a2,
                                  long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)g_mono_clock_offset_ms;
}

extern void mono_posix_timer_adjust_clock(long long delta_ms)
    __attribute__((weak));

static long mono_sys_clock_adjust(long delta, long a1, long a2,
                                  long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    g_mono_clock_offset_ms += (long long)delta;
    if (mono_posix_timer_adjust_clock) {
        mono_posix_timer_adjust_clock((long long)delta);
    }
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
    process_mt_pid_t pid = process_mt_current();
    if (pid <= 0 || !entry || !stack_top) {
        return OA_MONO_EINVAL;
    }
    if (mono_syscall_from_user() &&
        (!mono_syscall_user_code_ok((unsigned long)entry) ||
         !mono_syscall_user_stack_ok((unsigned long)stack_top))) {
        return OA_MONO_EINVAL;
    }
    process_mt_tid_t tid = process_mt_thread_create_user(
        pid, mono_syscall_entry(entry), mono_syscall_uptr(arg),
        mono_syscall_uptr(stack_top), (unsigned int)flags);
    if (tid <= 0) {
        return (long)tid;
    }
    (void)signal_mt_thread_copy(
        (signal_mt_tid_t)process_mt_thread_current(), (signal_mt_tid_t)tid);
    if (tls != 0 &&
        process_mt_thread_set_tls(tid, (unsigned long)tls) != 0) {
        (void)process_mt_thread_exit(tid, OA_MONO_EINVAL);
        return OA_MONO_EINVAL;
    }
    if (a5 != 0) {
        int out = (int)tid;
        if (copy_to_user((void *)(unsigned long)a5, &out, sizeof(out)) != 0) {
            return OA_MONO_EFAULT;
        }
    }
    return (long)tid;
}

static long mono_sys_futex(long op, long uaddr, long value, long timeout_ms,
                           long a4, long a5) {
    (void)a4;
    (void)a5;
    void *ptr = mono_syscall_uptr(uaddr);
    int from_user = mono_syscall_from_user();
    int priv = (op & OA_MONO_FUTEX_PRIVATE) != 0;
    op &= ~OA_MONO_FUTEX_PRIVATE;
    if (op == OA_MONO_FUTEX_WAIT) {
        if (from_user) {
            if (!ptr || (((unsigned long)ptr) & 3UL) != 0) {
                return OA_MONO_EINVAL;
            }
            if (!user_range_ok(ptr, sizeof(unsigned int))) {
                return OA_MONO_EFAULT;
            }
            unsigned int word = 0;
            if (copy_from_user(&word, ptr, sizeof(word)) != 0) {
                return OA_MONO_EFAULT;
            }
            if (word != (unsigned int)value) {
                return OA_MONO_EAGAIN;
            }
        }
        return (long)futex_wait_priv(ptr, (unsigned int)value, priv);
    }
    if (op == OA_MONO_FUTEX_WAKE) {
        if (from_user) {
            if (!ptr || (((unsigned long)ptr) & 3UL) != 0) {
                return OA_MONO_EINVAL;
            }
            if (!user_range_ok(ptr, sizeof(unsigned int))) {
                return OA_MONO_EFAULT;
            }
        }
        return (long)futex_wake_priv(ptr, (int)value, priv);
    }
    if (op == OA_MONO_FUTEX_WAIT_TIMEOUT) {
        if (timeout_ms <= 0) {
            return OA_MONO_EINVAL;
        }
        if (from_user) {
            if (!ptr || (((unsigned long)ptr) & 3UL) != 0) {
                return OA_MONO_EINVAL;
            }
            if (!user_range_ok(ptr, sizeof(unsigned int))) {
                return OA_MONO_EFAULT;
            }
            unsigned int word = 0;
            if (copy_from_user(&word, ptr, sizeof(word)) != 0) {
                return OA_MONO_EFAULT;
            }
            if (word != (unsigned int)value) {
                return OA_MONO_EAGAIN;
            }
        }
        unsigned long hz = (unsigned long)timer_freq();
        if (hz == 0) {
            hz = 1;
        }
        unsigned long long ms = (unsigned long long)timeout_ms;
        unsigned long long ticks = 0;
        if (ms > (~0ULL - 999ULL) / hz) {
            ticks = ~0ULL / 2;
        } else {
            ticks = (ms * hz + 999ULL) / 1000ULL;
        }
        if (ticks == 0) {
            ticks = 1;
        }
        unsigned long long now = timer_ticks();
        if (ticks > ~0ULL - now) {
            ticks = ~0ULL - now;
        }
        return (long)futex_wait_until_priv(ptr, (unsigned int)value,
                                          now + ticks, priv);
    }
    return OA_MONO_EINVAL;
}

static long mono_sys_yield(long a0, long a1, long a2, long a3,
                           long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    syscall_set_switch_frame(thread_frame(thread_current()));
    return 0;
}

int mono_syscall_init(void) {
    for (int i = 0; i < OA_MONO_SYSCALL_MAX; i++) {
        g_table[i] = 0;
    }
    g_switch_frame = 0;
    if (mono_syscall_register(OA_MONO_SYS_WRITE, mono_sys_write) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TICKS, mono_sys_ticks) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETPID, mono_sys_getpid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_POWEROFF, mono_sys_poweroff) != 0 ||
        mono_syscall_register(OA_MONO_SYS_EXIT, mono_sys_exit) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETTID, mono_sys_gettid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_EXIT_GROUP,
                              mono_sys_exit_group) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SET_TLS, mono_sys_set_tls) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GET_TLS, mono_sys_get_tls) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CLONE, mono_sys_clone) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FUTEX, mono_sys_futex) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETPPID, mono_sys_getppid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CLOCK_OFFSET,
                              mono_sys_clock_offset) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CLOCK_ADJUST,
                              mono_sys_clock_adjust) != 0 ||
        mono_syscall_register(OA_MONO_SYS_YIELD, mono_sys_yield) != 0) {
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

__attribute__((weak)) void mono_posix_prepare_call(void);

long mono_syscall_dispatch_frame(unsigned int nr,
                                 long a0, long a1, long a2,
                                 long a3, long a4, long a5,
                                 void *frame) {
    if (nr >= OA_MONO_SYSCALL_MAX || !g_table[nr]) {
        return OA_MONO_ENOSYS;
    }
    void *previous_frame = g_dispatch_frame;
    g_dispatch_frame = frame;
    if (mono_posix_prepare_call) {
        mono_posix_prepare_call();
    }
    long ret = g_table[nr](a0, a1, a2, a3, a4, a5);
    g_dispatch_frame = previous_frame;
    return ret;
}

long mono_syscall_dispatch(unsigned int nr,
                           long a0, long a1, long a2,
                           long a3, long a4, long a5) {
    return mono_syscall_dispatch_frame(nr, a0, a1, a2, a3, a4, a5, 0);
}

static void syscall_futex_timeout(void *arg) {
    (void)arg;
    (void)futex_wake_expired(timer_ticks());
}

static void syscall_futex_cleanup(process_mt_pid_t pid) {
    (void)futex_remove_pid((int)pid);
}

static int syscall_signal_lifecycle(const process_mt_event_t *ev) {
    if (!ev) {
        return 0;
    }
    switch (ev->type) {
    case OA_PROCESS_MT_EVENT_PROCESS_CREATE:
        return signal_mt_process_create((signal_mt_pid_t)ev->pid);
    case OA_PROCESS_MT_EVENT_PROCESS_FORK:
        return signal_mt_process_fork((signal_mt_pid_t)ev->parent,
                                      (signal_mt_pid_t)ev->pid);
    case OA_PROCESS_MT_EVENT_PROCESS_REMOVE:
        (void)signal_mt_process_remove((signal_mt_pid_t)ev->pid);
        return 0;
    case OA_PROCESS_MT_EVENT_PROCESS_EXIT:
        (void)signal_mt_process_remove((signal_mt_pid_t)ev->pid);
        if (ev->parent > 0 && !ev->nocldwait) {
            process_mt_info_t info;
            if (process_mt_info((process_mt_pid_t)ev->parent, &info) == 0 &&
                info.state != 3) {
                int code = ev->code;
                (void)signal_mt_process_send_info(
                    (signal_mt_pid_t)ev->parent, 17, (int)ev->pid,
                    code < 0 ? 2 : 1, code);
            }
        }
        return 0;
    case OA_PROCESS_MT_EVENT_PARENT_STATUS:
        (void)signal_mt_process_send_info((signal_mt_pid_t)ev->parent, 17,
                                          (int)ev->pid, ev->code, 0);
        return 0;
    case OA_PROCESS_MT_EVENT_THREAD_COPY:
        (void)signal_mt_thread_copy((signal_mt_tid_t)ev->parent_tid,
                                    (signal_mt_tid_t)ev->tid);
        return 0;
    case OA_PROCESS_MT_EVENT_THREAD_EXIT:
        (void)signal_mt_thread_clear((signal_mt_tid_t)ev->tid);
        return 0;
    default:
        return 0;
    }
}

int syscall_init(void) {
    int rc = futex_init();
    if (rc != 0) {
        return rc;
    }
    if (signal_mt_init() != OA_SIGNAL_MT_OK) {
        return -22;
    }
    rc = mono_syscall_init();
    if (rc != 0) {
        return rc;
    }
    rc = timer_add_handler(syscall_futex_timeout, 0);
    if (rc != 0) {
        return rc;
    }
    (void)process_mt_add_cleanup_hook(syscall_futex_cleanup);
    rc = process_mt_add_lifecycle_hook(syscall_signal_lifecycle);
    if (rc != 0) {
        return rc;
    }
    return 0;
}

int syscall_register(unsigned int nr, oa_syscall_fn fn) {
    return mono_syscall_register(nr, (mono_syscall_fn)fn);
}

long syscall_dispatch(unsigned int nr, long a0, long a1, long a2,
                      long a3, long a4, long a5) {
    return mono_syscall_dispatch(nr, a0, a1, a2, a3, a4, a5);
}

void syscall_set_switch_frame(void *frame) {
    g_switch_frame = frame;
}

void *syscall_take_switch_frame(void) {
    void *frame = g_switch_frame;
    g_switch_frame = 0;
    return frame;
}
