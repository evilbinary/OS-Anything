/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * musl syscall group: signals, futex, thread/TLS related syscalls.
 */

#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"
#include "pthread_impl.h"

long __oa_musl_cancel_check(long nr) {
    if (nr == SYS_close) {
        return 0;
    }
    pthread_t self = __pthread_self();
    if (!self || !self->cancel) {
        return 0;
    }
    if (self->canceldisable == PTHREAD_CANCEL_ENABLE ||
        self->cancelasync) {
        return __cancel();
    }
    if (self->canceldisable == PTHREAD_CANCEL_MASKED) {
        self->canceldisable = PTHREAD_CANCEL_DISABLE;
        return -ECANCELED;
    }
    return 0;
}

static void musl_sigcancel_noop(int sig, oa_siginfo_t *info, void *ctx) {
    (void)sig;
    (void)info;
    (void)ctx;
}

long musl_sys_thread(long nr, long a0, long a1, long a2, long a3,
                     long a4, long a5) {
    switch (nr) {
    case SYS_rt_sigaction: {
        struct {
            void (*handler)(int);
            unsigned long flags;
            void (*restorer)(void);
            unsigned int mask[2];
        } *ksa = (void *)(unsigned long)a1;
        struct {
            void (*handler)(int);
            unsigned long flags;
            void (*restorer)(void);
            unsigned int mask[2];
        } *kso = (void *)(unsigned long)a2;
        oa_sigaction_t act;
        oa_sigaction_t prev;
        if (ksa) {
            memset(&act, 0, sizeof(act));
            act.flags = (int)(ksa->flags &
                              (OA_SA_SIGINFO | OA_SA_NODEFER |
                               OA_SA_RESETHAND | OA_SA_RESTART |
                               OA_SA_NOCLDSTOP | OA_SA_NOCLDWAIT |
                               OA_SA_ONSTACK));
            act.mask = (unsigned long)ksa->mask[0] |
                       ((unsigned long)ksa->mask[1] << 32);
            if (ksa->flags & OA_SA_SIGINFO) {
                act.sigaction_fn =
                    (void (*)(int, oa_siginfo_t *, void *))ksa->handler;
            } else {
                act.handler = ksa->handler;
            }
            if ((int)a0 == SIGCANCEL) {
                /* libuser delivers SA_SIGINFO handlers without a machine
                 * ucontext frame, so musl's cancel_handler cannot patch the
                 * interrupted PC.  The signal is only used to interrupt the
                 * blocking syscall; __oa_musl_cancel_check() performs the
                 * actual deferred cancellation. */
                memset(&act, 0, sizeof(act));
                act.flags = OA_SA_SIGINFO;
                act.sigaction_fn = musl_sigcancel_noop;
            }
        }
        long rc = oa_sigaction((int)a0, ksa ? &act : 0,
                               kso ? &prev : 0);
        if (rc < 0) {
            return rc;
        }
        if (kso) {
            memset(kso, 0, sizeof(*kso));
            if (prev.flags & OA_SA_SIGINFO) {
                kso->handler =
                    (void (*)(int))prev.sigaction_fn;
            } else {
                kso->handler = prev.handler;
            }
            kso->flags = (unsigned long)prev.flags;
            kso->mask[0] = (unsigned int)prev.mask;
            kso->mask[1] = (unsigned int)(prev.mask >> 32);
        }
        return 0;
    }
    case SYS_rt_sigprocmask: {
        unsigned long mask = 0;
        unsigned long oldmask = 0;
        if (a1) {
            memcpy(&mask, (const void *)(unsigned long)a1, sizeof(mask));
        }
        long rc = oa_sigprocmask_mask((int)a0, mask,
                                      a2 ? &oldmask : 0);
        if (rc < 0) {
            return rc;
        }
        if (a2) {
            memcpy((void *)(unsigned long)a2, &oldmask, sizeof(oldmask));
        }
        return 0;
    }
    case SYS_rt_sigpending: {
        unsigned long pending = 0;
        long rc = oa_sigpending_mask(&pending);
        if (rc < 0) {
            return rc;
        }
        if (a0) {
            memcpy((void *)(unsigned long)a0, &pending, sizeof(pending));
        }
        return 0;
    }
    case SYS_rt_sigsuspend: {
        unsigned long mask = 0;
        if (a0) {
            memcpy(&mask, (const void *)(unsigned long)a0, sizeof(mask));
        }
        return oa_sigsuspend_mask(mask);
    }
    case SYS_tkill:
        return oa_tkill(a0, a1);
    case SYS_tgkill:
        if (a0 != 0 && a0 != oa_getpid()) {
            return -ESRCH;
        }
        return oa_tkill(a1, a2);
    case SYS_kill: {
        long pid = (long)a0;
        long sig = (long)a1;
        extern unsigned int __oa_musl_euid(void);
        if (pid > 0 && pid != oa_getpid()) {
            if (sig == 0) {
                long chk = oa_kill(pid, 0);
                if (chk < 0) {
                    return chk;
                }
            }
            if (pid == 1 && __oa_musl_euid() != 0) {
                return -EPERM;
            }
        }
        return oa_kill(pid, sig);
    }
    case SYS_rt_sigqueueinfo: {
        const siginfo_t *si = (const siginfo_t *)(unsigned long)a2;
        long value = 0;
        if (si) {
            value = (long)si->si_value.sival_ptr;
        }
        long pid = (long)a0;
        long sig = (long)a1;
        if (pid == 1 && pid != oa_getpid()) {
            extern unsigned int __oa_musl_euid(void);
            if (__oa_musl_euid() != 0) {
                return -EPERM;
            }
        }
        return oa_sigqueue(pid, sig, value);
    }
    case SYS_sigaltstack: {
        const oa_stack_t *ss =
            (const oa_stack_t *)(unsigned long)a0;
        oa_stack_t *old = (oa_stack_t *)(unsigned long)a1;
        return oa_sigaltstack(ss, old);
    }
    case SYS_futex: {
        void *uaddr = (void *)(unsigned long)a0;
        int op = (int)a1;
        int base = op & 0x7f;
        int priv = (op & 0x80) != 0;
        int val = (int)a2;
        const struct timespec *ts =
            (const struct timespec *)(unsigned long)a3;
        (void)a4;
        (void)a5;
        if (base == 0 || base == 9) {
            if (base == 9 && a5 == 0) {
                return -EINVAL;
            }
            long timeout_ms = 0;
            int has_timeout = ts != 0;
            if (ts) {
                if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
                    ts->tv_nsec >= 1000000000L) {
                    return -EINVAL;
                }
                long long raw_ms =
                    (long long)ts->tv_sec * 1000LL +
                    (ts->tv_nsec + 999999L) / 1000000L;
                long long wait_ms = raw_ms;
                if (base == 9) {
                    int clk = (op & 0x100) ? 0 : 1;
                    long long now = musl_clock_ms_for(clk);
                    if (now < 0) {
                        return now;
                    }
                    wait_ms -= now;
                    if (wait_ms <= 0) {
                        return -ETIMEDOUT;
                    }
                }
                timeout_ms = wait_ms > 0x7fffffffLL
                                 ? 0x7fffffffL
                                 : (long)wait_ms;
                if (timeout_ms == 0) {
                    timeout_ms = 1;
                }
            }
            long rc = has_timeout
                          ? oa_futex_wait_timeout(uaddr,
                                                  (unsigned int)val,
                                                  (unsigned long)timeout_ms,
                                                  priv)
                          : oa_futex_wait(uaddr, (unsigned int)val, priv);
            if (rc == OA_FUTEX_CANCELED) {
                return -EINTR;
            }
            if (rc == 0 && has_timeout) {
                unsigned int word = __atomic_load_n(
                    (unsigned int *)uaddr, __ATOMIC_ACQUIRE);
                if (word == (unsigned int)val) {
                    return -ETIMEDOUT;
                }
            }
            return rc;
        }
        if (base == 1 || base == 10) {
            if (base == 10 && a5 == 0) {
                return -EINVAL;
            }
            return oa_futex_wake(uaddr, val, priv);
        }
        if (base == 3 || base == 4) {
            (void)oa_futex_wake(uaddr, 0x7fffffff, priv);
            void *uaddr2 = (void *)(unsigned long)a4;
            if (uaddr2) {
                (void)oa_futex_wake(uaddr2, 0x7fffffff, priv);
            }
            return 0;
        }
        return -ENOSYS;
    }
    case SYS_rt_sigtimedwait: {
        const void *setp = (const void *)(unsigned long)a0;
        void *infop = (void *)(unsigned long)a1;
        const struct timespec *ts =
            (const struct timespec *)(unsigned long)a2;
        unsigned long size = (unsigned long)a3;
        if (size != 8) {
            return -EINVAL;
        }
        if (!setp) {
            return -EFAULT;
        }
        unsigned long mask = 0;
        memcpy(&mask, setp, sizeof(mask));
        long timeout_ms = -1;
        if (ts) {
            if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
                ts->tv_nsec >= 1000000000L) {
                return -EINVAL;
            }
            long long ms = (long long)ts->tv_sec * 1000LL +
                           (ts->tv_nsec + 999999L) / 1000000L;
            if (ms > 0x7fffffffLL) {
                ms = 0x7fffffffLL;
            }
            timeout_ms = (long)ms;
        }
        oa_siginfo_t info;
        long rc = oa_sigtimedwait_mask(mask, &info, timeout_ms);
        if (rc < 0) {
            return rc;
        }
        if (infop) {
            memcpy(infop, &info, sizeof(info));
        }
        return rc;
    }
    case SYS_set_tid_address:
        return oa_gettid();
    case SYS_set_robust_list:
        return 0;
    case SYS_get_robust_list:
        return -ENOSYS;
    case SYS_membarrier:
        return 0;
    case SYS_rseq:
        return -ENOSYS;
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
