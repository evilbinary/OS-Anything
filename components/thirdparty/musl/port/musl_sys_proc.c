/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * musl syscall group: process identity, scheduling, time, rlimit, sysinfo.
 */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sched.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/timex.h>
#include <sys/times.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

long long musl_clock_ms_for(int clk) {
    return oa_clock_ms_for(clk);
}

static long musl_exec_call(const char *path, char *const argv[],
                           char *const envp[]) {
    musl_exec_prepare();
    long rc = oa_execve(path, argv, envp);
    if (rc < 0) {
        musl_exec_abort();
    }
    return rc;
}

static struct rlimit g_musl_rlimits[RLIM_NLIMITS];
static int g_musl_rlimits_ready;

static void musl_rlimits_init(void) {
    if (g_musl_rlimits_ready) {
        return;
    }
    g_musl_rlimits_ready = 1;
    for (int i = 0; i < RLIM_NLIMITS; i++) {
        g_musl_rlimits[i].rlim_cur = RLIM_INFINITY;
        g_musl_rlimits[i].rlim_max = RLIM_INFINITY;
    }
    g_musl_rlimits[RLIMIT_NOFILE].rlim_cur = 64;
    g_musl_rlimits[RLIMIT_NOFILE].rlim_max = 64;
    g_musl_rlimits[RLIMIT_STACK].rlim_cur = 8UL * 1024UL * 1024UL;
    g_musl_rlimits[RLIMIT_STACK].rlim_max = 8UL * 1024UL * 1024UL;
    g_musl_rlimits[RLIMIT_AS].rlim_cur = 256UL * 1024UL * 1024UL;
    g_musl_rlimits[RLIMIT_AS].rlim_max = 256UL * 1024UL * 1024UL;
    g_musl_rlimits[RLIMIT_DATA].rlim_cur = 128UL * 1024UL * 1024UL;
    g_musl_rlimits[RLIMIT_DATA].rlim_max = 128UL * 1024UL * 1024UL;
    g_musl_rlimits[RLIMIT_CORE].rlim_cur = 0;
    g_musl_rlimits[RLIMIT_CORE].rlim_max = 0;
}

static long musl_getrlimit_common(int resource, struct rlimit *out) {
    musl_rlimits_init();
    if (!out || resource < 0 || resource >= RLIM_NLIMITS) {
        return -EINVAL;
    }
    *out = g_musl_rlimits[resource];
    return 0;
}

static long musl_setrlimit_common(int resource, const struct rlimit *in) {
    musl_rlimits_init();
    if (!in || resource < 0 || resource >= RLIM_NLIMITS ||
        in->rlim_cur > in->rlim_max) {
        return -EINVAL;
    }
    g_musl_rlimits[resource] = *in;
    return 0;
}

static unsigned long long g_musl_rng_state;
static long musl_random_fill(void *buf, unsigned long len, unsigned int flags) {
    if (!buf && len) {
        return -EFAULT;
    }
    if (flags & ~0x7U) {
        return -EINVAL;
    }
    if (g_musl_rng_state == 0) {
        g_musl_rng_state =
            ((unsigned long long)oa_clock_ms() << 32) ^
            (unsigned long long)(unsigned long)&g_musl_rng_state ^
            ((unsigned long long)oa_getpid() << 16) ^
            0x9e3779b97f4a7c15ULL;
    }
    unsigned char *out = (unsigned char *)buf;
    for (unsigned long i = 0; i < len; i++) {
        unsigned long long x = g_musl_rng_state;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        g_musl_rng_state = x;
        out[i] = (unsigned char)(x >> 24);
    }
    return (long)len;
}

static unsigned long g_musl_affinity = 1;
static int g_musl_nice;
static int g_musl_policy = SCHED_OTHER;
static int g_musl_priority;
static struct itimerval g_musl_itimer[3];
static char g_musl_hostname[64] = "oa";
static char g_musl_domainname[64] = "(none)";
static char g_musl_prctl_name[16] = "init";


static struct timex g_musl_timex;
static int g_musl_timex_ready;

static void musl_timex_init_state(void) {
    if (g_musl_timex_ready) {
        return;
    }
    g_musl_timex_ready = 1;
    memset(&g_musl_timex, 0, sizeof(g_musl_timex));
    g_musl_timex.tick = 10000;
    g_musl_timex.precision = 1;
    g_musl_timex.tolerance = 32768000;
    g_musl_timex.status = STA_UNSYNC;
}

static void musl_timex_refresh_time(struct timex *tx) {
    long long ms = musl_clock_ms_for(CLOCK_REALTIME);
    if (ms >= 0) {
        tx->time.tv_sec = (time_t)(ms / 1000LL);
        tx->time.tv_usec = (suseconds_t)((ms % 1000LL) * 1000LL);
    }
}

static long musl_do_adjtimex(struct timex *tx) {
    if (!tx) {
        return -EFAULT;
    }
    musl_timex_init_state();
    unsigned int modes = tx->modes;
    if (modes == 0 || modes == ADJ_OFFSET_SS_READ) {
        tx->modes = 0;
        tx->offset = g_musl_timex.offset;
        tx->freq = g_musl_timex.freq;
        tx->maxerror = g_musl_timex.maxerror;
        tx->esterror = g_musl_timex.esterror;
        tx->status = g_musl_timex.status;
        tx->constant = g_musl_timex.constant;
        tx->precision = g_musl_timex.precision;
        tx->tolerance = g_musl_timex.tolerance;
        tx->tick = g_musl_timex.tick;
        tx->ppsfreq = g_musl_timex.ppsfreq;
        tx->jitter = g_musl_timex.jitter;
        tx->shift = g_musl_timex.shift;
        tx->stabil = g_musl_timex.stabil;
        tx->jitcnt = g_musl_timex.jitcnt;
        tx->calcnt = g_musl_timex.calcnt;
        tx->errcnt = g_musl_timex.errcnt;
        tx->stbcnt = g_musl_timex.stbcnt;
        tx->tai = g_musl_timex.tai;
        musl_timex_refresh_time(tx);
        return (g_musl_timex.status & STA_UNSYNC) ? TIME_ERROR : TIME_OK;
    }
    const unsigned int allowed =
        ADJ_OFFSET | ADJ_FREQUENCY | ADJ_MAXERROR | ADJ_ESTERROR |
        ADJ_STATUS | ADJ_TIMECONST | ADJ_TAI | ADJ_SETOFFSET |
        ADJ_MICRO | ADJ_NANO | ADJ_TICK | 0x8000U;
    if (modes & ~allowed) {
        return -EINVAL;
    }
    int nano = (modes & ADJ_NANO) != 0;
    if (modes & ADJ_SETOFFSET) {
        if (tx->time.tv_usec >= 1000000L) {
            return -EINVAL;
        }
        long long delta_ms = (long long)tx->time.tv_sec * 1000LL +
                             (long long)tx->time.tv_usec / 1000LL;
        oa_clock_adjust_realtime_ms(delta_ms);
    }
    if (modes & ADJ_OFFSET) {
        long long delta_ms;
        if (nano) {
            delta_ms = (long long)tx->offset / 1000000LL;
        } else {
            delta_ms = (long long)tx->offset / 1000LL;
        }
        g_musl_timex.offset = tx->offset;
        oa_clock_adjust_realtime_ms(delta_ms);
        g_musl_timex.status &= ~STA_UNSYNC;
    }
    if (modes & ADJ_FREQUENCY) {
        g_musl_timex.freq = tx->freq;
    }
    if (modes & ADJ_MAXERROR) {
        g_musl_timex.maxerror = tx->maxerror;
    }
    if (modes & ADJ_ESTERROR) {
        g_musl_timex.esterror = tx->esterror;
    }
    if (modes & ADJ_STATUS) {
        unsigned int ronly = g_musl_timex.status & STA_RONLY;
        g_musl_timex.status =
            (int)(ronly | ((unsigned int)tx->status & ~(unsigned int)STA_RONLY));
    }
    if (modes & ADJ_TIMECONST) {
        g_musl_timex.constant = tx->constant;
    }
    if (modes & ADJ_TAI) {
        g_musl_timex.tai = tx->tai;
    }
    if (modes & ADJ_TICK) {
        g_musl_timex.tick = tx->tick;
    }
    tx->status = g_musl_timex.status;
    tx->precision = g_musl_timex.precision;
    tx->tolerance = g_musl_timex.tolerance;
    tx->tick = g_musl_timex.tick;
    tx->tai = g_musl_timex.tai;
    musl_timex_refresh_time(tx);
    return (g_musl_timex.status & STA_UNSYNC) ? TIME_ERROR : TIME_OK;
}

typedef struct {
    unsigned long long val;
    unsigned long long uaddr;
    unsigned int flags;
    unsigned int reserved;
} musl_futex_waitv_t;

static long musl_futex_waitv_impl(const musl_futex_waitv_t *waiters,
                                  unsigned int nr, unsigned int flags,
                                  const struct timespec *timeout,
                                  int clockid) {
    if (flags != 0 || !waiters || nr == 0 || nr > 128) {
        return -EINVAL;
    }
    if (clockid != CLOCK_REALTIME && clockid != CLOCK_MONOTONIC &&
        clockid != CLOCK_BOOTTIME) {
        return -EINVAL;
    }
    for (unsigned int i = 0; i < nr; i++) {
        if ((waiters[i].flags & ~(2U | 128U)) != 0 ||
            (waiters[i].uaddr & 3ULL) != 0) {
            return -EINVAL;
        }
    }
    long long deadline = -1;
    if (timeout) {
        if (timeout->tv_sec < 0 || timeout->tv_nsec < 0 ||
            timeout->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long now = musl_clock_ms_for(clockid);
        if (now < 0) {
            return (long)now;
        }
        deadline = now + (long long)timeout->tv_sec * 1000LL +
                   (timeout->tv_nsec + 999999L) / 1000000L;
    }
    for (;;) {
        for (unsigned int i = 0; i < nr; i++) {
            unsigned int word = __atomic_load_n(
                (unsigned int *)(unsigned long)waiters[i].uaddr,
                __ATOMIC_ACQUIRE);
            if (word != (unsigned int)waiters[i].val) {
                return -EAGAIN;
            }
        }
        if (deadline >= 0) {
            long long now = musl_clock_ms_for(clockid);
            if (now < 0) {
                return (long)now;
            }
            if (now >= deadline) {
                return -ETIMEDOUT;
            }
        }
        (void)oa_sleep_ms(1);
    }
}

static long musl_process_vm_copy(long pid, const struct iovec *local,
                                 unsigned long liovcnt,
                                 const struct iovec *remote,
                                 unsigned long riovcnt,
                                 unsigned long flags, int to_remote) {
    if (flags != 0 || liovcnt > 1024 || riovcnt > 1024 ||
        (liovcnt && !local) || (riovcnt && !remote)) {
        return -EINVAL;
    }
    long self = oa_getpid();
    if (pid < 0) {
        return -EINVAL;
    }
    if (pid != 0 && pid != self) {
        return -ESRCH;
    }
    unsigned long li = 0, ri = 0;
    unsigned long loff = 0, roff = 0;
    unsigned long long total = 0;
    while (li < liovcnt && ri < riovcnt) {
        const struct iovec *l = &local[li];
        const struct iovec *r = &remote[ri];
        if (!l->iov_base || !r->iov_base) {
            return total > 0 ? (long)total : -EFAULT;
        }
        if (loff >= l->iov_len) {
            li++;
            loff = 0;
            continue;
        }
        if (roff >= r->iov_len) {
            ri++;
            roff = 0;
            continue;
        }
        unsigned long ln = l->iov_len - loff;
        unsigned long rn = r->iov_len - roff;
        unsigned long n = ln < rn ? ln : rn;
        if (total + n > (unsigned long long)LONG_MAX) {
            n = (unsigned long)(LONG_MAX - total);
        }
        if (n == 0) {
            break;
        }
        unsigned char *lb = (unsigned char *)l->iov_base + loff;
        unsigned char *rb = (unsigned char *)r->iov_base + roff;
        if (to_remote) {
            memmove(rb, lb, n);
        } else {
            memmove(lb, rb, n);
        }
        total += n;
        loff += n;
        roff += n;
        if (loff >= l->iov_len) {
            li++;
            loff = 0;
        }
        if (roff >= r->iov_len) {
            ri++;
            roff = 0;
        }
    }
    return (long)total;
}


static long musl_do_waitid(int which, int pid, void *infop, int options,
                           void *ru) {
    if (!infop) {
        return -EFAULT;
    }
    if (options & ~(WNOHANG | WSTOPPED | WEXITED | WCONTINUED | WNOWAIT)) {
        return -EINVAL;
    }
    if (!(options & (WSTOPPED | WEXITED | WCONTINUED))) {
        return -EINVAL;
    }
    long target;
    switch (which) {
    case P_ALL:
        target = -1;
        break;
    case P_PID:
        if (pid <= 0) {
            return -EINVAL;
        }
        target = pid;
        break;
    case P_PGID:
        target = pid > 0 ? -(long)pid : -(long)oa_getpid();
        break;
    case P_PIDFD: {
        long p = oa_pidfd_pid(pid);
        if (p < 0) {
            return -EBADF;
        }
        target = p;
        break;
    }
    default:
        return -EINVAL;
    }
    int status = 0;
    long rc = oa_waitpid(target, &status, (options & WNOHANG) != 0);
    if (rc < 0) {
        return rc;
    }
    siginfo_t *info = (siginfo_t *)infop;
    memset(info, 0, sizeof(*info));
    info->si_signo = SIGCHLD;
    info->si_pid = (pid_t)rc;
    info->si_uid = 0;
    if (WIFEXITED(status)) {
        info->si_code = CLD_EXITED;
        info->si_status = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        info->si_code = CLD_KILLED;
        info->si_status = WTERMSIG(status);
    } else if (WIFSTOPPED(status)) {
        info->si_code = CLD_STOPPED;
        info->si_status = WSTOPSIG(status);
    } else if (WIFCONTINUED(status)) {
        info->si_code = CLD_CONTINUED;
        info->si_status = SIGCONT;
    } else {
        info->si_code = CLD_EXITED;
        info->si_status = 0;
    }
    if (ru) {
        memset(ru, 0, sizeof(struct rusage));
    }
    return 0;
}

static long musl_process_madvise_impl(int pidfd, const struct iovec *iov,
                                      unsigned long vlen, int advice,
                                      unsigned int flags) {
    (void)advice;
    if (flags != 0 || vlen > 1024 || (vlen && !iov)) {
        return -EINVAL;
    }
    long pid = oa_pidfd_pid(pidfd);
    if (pid < 0) {
        return -EBADF;
    }
    if (pid != oa_getpid()) {
        return -EPERM;
    }
    unsigned long long total = 0;
    for (unsigned long i = 0; i < vlen; i++) {
        if (iov[i].iov_len == 0) {
            continue;
        }
        if (!iov[i].iov_base) {
            return -EFAULT;
        }
        if (iov[i].iov_len > (unsigned long long)LONG_MAX - total) {
            return -EINVAL;
        }
        total += iov[i].iov_len;
    }
    return (long)total;
}


static int musl_clock_valid(int clk) {
    switch (clk) {
    case CLOCK_REALTIME:
    case CLOCK_MONOTONIC:
#ifdef CLOCK_PROCESS_CPUTIME_ID
    case CLOCK_PROCESS_CPUTIME_ID:
#endif
#ifdef CLOCK_THREAD_CPUTIME_ID
    case CLOCK_THREAD_CPUTIME_ID:
#endif
    case CLOCK_MONOTONIC_RAW:
#ifdef CLOCK_REALTIME_COARSE
    case CLOCK_REALTIME_COARSE:
#endif
#ifdef CLOCK_MONOTONIC_COARSE
    case CLOCK_MONOTONIC_COARSE:
#endif
    case CLOCK_BOOTTIME:
#ifdef CLOCK_REALTIME_ALARM
    case CLOCK_REALTIME_ALARM:
#endif
#ifdef CLOCK_BOOTTIME_ALARM
    case CLOCK_BOOTTIME_ALARM:
#endif
        return 1;
    default:
        return 0;
    }
}

static int musl_sleep_clock_valid(int clk) {
    return musl_clock_valid(clk) && clk != CLOCK_PROCESS_CPUTIME_ID &&
           clk != CLOCK_THREAD_CPUTIME_ID;
}

static int g_times_pid;
static long long g_times_start_ms;
static unsigned long g_times_child_ticks;

static void musl_times_reset_if_needed(int pid) {
    if (pid != g_times_pid) {
        g_times_pid = pid;
        g_times_start_ms = oa_clock_ms();
        g_times_child_ticks = 0;
    }
}

long musl_sys_proc(long nr, long a0, long a1, long a2, long a3,
                   long a4, long a5) {
    switch (nr) {
    case SYS_clock_gettime: {
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (!ts) {
            return -EFAULT;
        }
        if (!musl_clock_valid((int)a0)) {
            return -EINVAL;
        }
        long long ms = musl_clock_ms_for((int)a0);
        if (ms < 0) {
            return ms;
        }
        ts->tv_sec = (long)(ms / 1000LL);
        ts->tv_nsec = (long)(ms % 1000LL) * 1000000L;
        return 0;
    }
    case SYS_clock_getres: {
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (!musl_clock_valid((int)a0)) {
            return -EINVAL;
        }
        if (ts) {
            ts->tv_sec = 0;
            ts->tv_nsec = 10000000L;
        }
        return 0;
    }
    case SYS_nanosleep: {
        const struct timespec *req =
            (const struct timespec *)(unsigned long)a0;
        struct timespec *rem = (struct timespec *)(unsigned long)a1;
        if (!req) {
            return -EFAULT;
        }
        if (req->tv_sec < 0 || req->tv_nsec < 0 ||
            req->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long ms = (long long)req->tv_sec * 1000LL +
                       (req->tv_nsec + 999999L) / 1000000L;
        if (ms <= 0) {
            if (rem) {
                rem->tv_sec = 0;
                rem->tv_nsec = 0;
            }
            return 0;
        }
        long long start = musl_clock_ms_for(CLOCK_MONOTONIC);
        long rc = oa_sleep_ms((unsigned long)ms);
        if (rc == -EINTR) {
            if (rem) {
                long long now = musl_clock_ms_for(CLOCK_MONOTONIC);
                long long elapsed = (start >= 0 && now >= start)
                                        ? now - start
                                        : 0;
                long long left = ms - elapsed;
                if (left < 0) {
                    left = 0;
                }
                rem->tv_sec = (long)(left / 1000LL);
                rem->tv_nsec = (long)(left % 1000LL) * 1000000L;
            }
            return -EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
        if (rem) {
            rem->tv_sec = 0;
            rem->tv_nsec = 0;
        }
        return 0;
    }
    case SYS_clock_nanosleep: {
        int clk = (int)a0;
        int flags = (int)a1;
        const struct timespec *req =
            (const struct timespec *)(unsigned long)a2;
        struct timespec *rem = (struct timespec *)(unsigned long)a3;
        if (!musl_sleep_clock_valid(clk)) {
            return -EINVAL;
        }
        if (flags & ~1) {
            return -EINVAL;
        }
        if (!req) {
            return -EFAULT;
        }
        if (req->tv_sec < 0 || req->tv_nsec < 0 ||
            req->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long target = (long long)req->tv_sec * 1000LL +
                           (req->tv_nsec + 999999L) / 1000000L;
        if (flags & 1) {
            for (;;) {
                long long now = musl_clock_ms_for(clk);
                if (now < 0) {
                    return now;
                }
                long long remain = target - now;
                if (remain <= 0) {
                    return 0;
                }
                unsigned long slice =
                    remain > 50 ? 50UL : (unsigned long)remain;
                long rc = oa_sleep_ms(slice);
                if (rc == -EINTR) {
                    return -EINTR;
                }
                if (rc < 0 && rc != -95 && rc != -38) {
                    return rc;
                }
            }
        }
        if (target <= 0) {
            if (rem) {
                rem->tv_sec = 0;
                rem->tv_nsec = 0;
            }
            return 0;
        }
        long long start = musl_clock_ms_for(clk);
        long rc = oa_sleep_ms((unsigned long)target);
        if (rc == -EINTR) {
            if (rem) {
                long long now = musl_clock_ms_for(clk);
                long long elapsed = (start >= 0 && now >= start)
                                        ? now - start
                                        : 0;
                long long left = target - elapsed;
                if (left < 0) {
                    left = 0;
                }
                rem->tv_sec = (long)(left / 1000LL);
                rem->tv_nsec = (long)(left % 1000LL) * 1000000L;
            }
            return -EINTR;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
        return 0;
    }
    case SYS_gettimeofday: {
        struct timeval *tv = (struct timeval *)(unsigned long)a0;
        if (tv) {
            long long ms = musl_clock_ms_for(0);
            if (ms < 0) {
                return ms;
            }
            tv->tv_sec = (long)(ms / 1000LL);
            tv->tv_usec = (long)(ms % 1000LL) * 1000L;
        }
        return 0;
    }
    case SYS_sched_yield:
        return 0;
    case SYS_uname: {
        struct utsname *u = (struct utsname *)(unsigned long)a0;
        if (!u) {
            return -EFAULT;
        }
        memset(u, 0, sizeof(*u));
        const char *vals[5] = {"OS-Anything", g_musl_hostname, "0.1", "0.1",
                               "aarch64"};
        size_t caps[5] = {
            sizeof(u->sysname), sizeof(u->nodename), sizeof(u->release),
            sizeof(u->version), sizeof(u->machine)
        };
        char *dsts[5] = {u->sysname, u->nodename, u->release, u->version,
                         u->machine};
        for (int i = 0; i < 5; i++) {
            size_t n = strlen(vals[i]);
            if (n >= caps[i]) {
                n = caps[i] - 1;
            }
            memcpy(dsts[i], vals[i], n);
            dsts[i][n] = 0;
        }
        return 0;
    }
    case SYS_getppid: {
        long value = oa_getppid();
        return value >= 0 ? value : 0;
    }
    case SYS_clone:
        if (a1 == 0) {
            long rc = oa_fork();
            if (rc == 0) {
                memset(g_musl_itimer, 0, sizeof(g_musl_itimer));
                g_times_pid = 0;
                g_times_child_ticks = 0;
            }
            return rc;
        }
        return -ENOSYS;
    case SYS_wait4: {
        int options = (int)a2;
        long rc = oa_waitpid((long)a0, (int *)(unsigned long)a1,
                             (options & 1) != 0);
        if (rc > 0) {
            musl_times_reset_if_needed((int)oa_getpid());
            g_times_child_ticks += 10;
        }
        return rc;
    }
    case SYS_execve: {
        return musl_exec_call((const char *)(unsigned long)a0,
                              (char *const *)(unsigned long)a1,
                              (char *const *)(unsigned long)a2);
    }
    case SYS_execveat: {
        int dirfd = (int)a0;
        const char *path = (const char *)(unsigned long)a1;
        char *const *argv = (char *const *)(unsigned long)a2;
        char *const *envp = (char *const *)(unsigned long)a3;
        int flags = (int)a4;
        if (!path) {
            return -EFAULT;
        }
        if (flags & ~(AT_EMPTY_PATH | AT_SYMLINK_NOFOLLOW)) {
            return -EINVAL;
        }
        char abs[256];
        long rc;
        if (path[0] == 0) {
            if (!(flags & AT_EMPTY_PATH)) {
                return -ENOENT;
            }
            rc = musl_fd_path_for_exec(dirfd, abs, sizeof(abs));
        } else {
            rc = musl_resolve_at(dirfd, path, abs, sizeof(abs));
        }
        if (rc != 0) {
            return rc;
        }
        if (flags & AT_SYMLINK_NOFOLLOW) {
            oa_stat_t st;
            if (oa_lstat(abs, &st) == 0 && st.type == 3) {
                return -ELOOP;
            }
        }
        return musl_exec_call(abs, argv, envp);
    }
    case SYS_getpid: {
        long value = oa_getpid();
        return value >= 0 ? value : 1;
    }
    case SYS_gettid: {
        long value = oa_gettid();
        return value >= 0 ? value : 1;
    }
    case SYS_getuid:
        return oa_getuid();
    case SYS_geteuid:
        return oa_geteuid();
    case SYS_getgid:
        return oa_getgid();
    case SYS_getegid:
        return oa_getegid();
    case SYS_exit:
        __oa_musl_clear_child_tid();
        (void)oa_exit((int)a0);
        return 0;
    case SYS_exit_group:
        (void)oa_exit_group((int)a0);
        return 0;
    case SYS_setregid:
    case SYS_setgid:
    case SYS_setreuid:
    case SYS_setuid:
    case SYS_setresuid:
    case SYS_setresgid:
    case SYS_setfsuid:
    case SYS_setfsgid:
        return 0;
    case SYS_getresuid:
    case SYS_getresgid: {
        unsigned int *x = (unsigned int *)(unsigned long)a0;
        unsigned int *y = (unsigned int *)(unsigned long)a1;
        unsigned int *z = (unsigned int *)(unsigned long)a2;
        if (!x || !y || !z) {
            return -EFAULT;
        }
        *x = 0;
        *y = 0;
        *z = 0;
        return 0;
    }
    case SYS_getgroups: {
        int size = (int)a0;
        if (size < 0) {
            return -EINVAL;
        }
        if (size > 0 && !a1) {
            return -EFAULT;
        }
        return 0;
    }
    case SYS_setgroups:
        return (int)a0 < 0 ? -EINVAL : 0;
    case SYS_setpgid:
        return oa_setpgid((long)a0, (long)a1);
    case SYS_getpgid:
        return oa_getpgid((long)a0);
    case SYS_setsid:
        return oa_setsid();
    case SYS_getsid:
        return oa_getsid((long)a0);
    case SYS_getcpu: {
        unsigned int *cpu = (unsigned int *)(unsigned long)a0;
        unsigned int *node = (unsigned int *)(unsigned long)a1;
        long v = oa_getcpu();
        if (cpu) {
            *cpu = v >= 0 ? (unsigned int)v : 0;
        }
        if (node) {
            *node = 0;
        }
        return 0;
    }
    case SYS_getpriority:
        if ((int)a0 < 0 || (int)a0 > 2) {
            return -EINVAL;
        }
        return 20 - g_musl_nice;
    case SYS_setpriority: {
        if ((int)a0 < 0 || (int)a0 > 2) {
            return -EINVAL;
        }
        int nice = (int)a2;
        if (nice < -20) {
            nice = -20;
        }
        if (nice > 19) {
            nice = 19;
        }
        g_musl_nice = nice;
        return 0;
    }
    case SYS_getrlimit: {
        struct rlimit *out = (struct rlimit *)(unsigned long)a1;
        return musl_getrlimit_common((int)a0, out);
    }
    case SYS_setrlimit: {
        const struct rlimit *in = (const struct rlimit *)(unsigned long)a1;
        return musl_setrlimit_common((int)a0, in);
    }
    case SYS_prlimit64: {
        int pid = (int)a0;
        int resource = (int)a1;
        const struct rlimit *in = (const struct rlimit *)(unsigned long)a2;
        struct rlimit *old = (struct rlimit *)(unsigned long)a3;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        struct rlimit current;
        long rc = musl_getrlimit_common(resource, &current);
        if (rc < 0) {
            return rc;
        }
        if (old) {
            *old = current;
        }
        if (in) {
            return musl_setrlimit_common(resource, in);
        }
        return 0;
    }
    case SYS_getrusage: {
        int who = (int)a0;
        struct rusage *u = (struct rusage *)(unsigned long)a1;
        if (who != RUSAGE_SELF && who != RUSAGE_CHILDREN &&
            who != RUSAGE_THREAD) {
            return -EINVAL;
        }
        if (!u) {
            return -EFAULT;
        }
        memset(u, 0, sizeof(*u));
        return 0;
    }
    case SYS_times: {
        struct tms *t = (struct tms *)(unsigned long)a0;
        long ms = oa_clock_ms();
        if (ms < 0) {
            ms = 0;
        }
        int pid = (int)oa_getpid();
        musl_times_reset_if_needed(pid);
        if (t) {
            long elapsed = ms - (long)g_times_start_ms;
            if (elapsed < 0) {
                elapsed = 0;
            }
            memset(t, 0, sizeof(*t));
            t->tms_utime = (clock_t)(elapsed / 10);
            t->tms_stime = 0;
            t->tms_cutime = (clock_t)g_times_child_ticks;
            t->tms_cstime = 0;
        }
        return ms / 10;
    }
    case SYS_sysinfo: {
        struct sysinfo *si = (struct sysinfo *)(unsigned long)a0;
        if (!si) {
            return -EFAULT;
        }
        memset(si, 0, sizeof(*si));
        long ms = oa_clock_ms();
        si->uptime = ms > 0 ? (unsigned long)(ms / 1000) : 0;
        si->totalram = 256UL * 1024UL * 1024UL;
        si->freeram = 128UL * 1024UL * 1024UL;
        si->procs = 1;
        si->mem_unit = 1;
        return 0;
    }
    case SYS_getitimer: {
        int which = (int)a0;
        struct itimerval *out = (struct itimerval *)(unsigned long)a1;
        if (which < 0 || which > 2) {
            return -EINVAL;
        }
        if (!out) {
            return -EFAULT;
        }
        *out = g_musl_itimer[which];
        return 0;
    }
    case SYS_setitimer: {
        int which = (int)a0;
        const struct itimerval *in =
            (const struct itimerval *)(unsigned long)a1;
        struct itimerval *old = (struct itimerval *)(unsigned long)a2;
        if (which < 0 || which > 2) {
            return -EINVAL;
        }
        if (!in) {
            return -EFAULT;
        }
        if (old) {
            *old = g_musl_itimer[which];
        }
        g_musl_itimer[which] = *in;
        return 0;
    }
    case SYS_clock_settime: {
        int clk = (int)a0;
        const struct timespec *ts =
            (const struct timespec *)(unsigned long)a1;
        if (!ts) {
            return -EFAULT;
        }
        if (!musl_clock_valid(clk) || clk != CLOCK_REALTIME) {
            return -EINVAL;
        }
        if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
            ts->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long target = (long long)ts->tv_sec * 1000LL +
                           ts->tv_nsec / 1000000L;
        long long current = musl_clock_ms_for(clk);
        if (current < 0) {
            return (long)current;
        }
        oa_clock_adjust_realtime_ms(target - current);
        return 0;
    }
    case SYS_settimeofday: {
        const struct timeval *tv =
            (const struct timeval *)(unsigned long)a0;
        if (!tv || tv->tv_sec < 0 || tv->tv_usec < 0 ||
            tv->tv_usec >= 1000000L) {
            return -EINVAL;
        }
        long long target = (long long)tv->tv_sec * 1000LL +
                           tv->tv_usec / 1000L;
        long long current = musl_clock_ms_for(CLOCK_REALTIME);
        if (current < 0) {
            return (long)current;
        }
        oa_clock_adjust_realtime_ms(target - current);
        return 0;
    }
    case SYS_getrandom:
        return musl_random_fill((void *)(unsigned long)a0,
                                (unsigned long)a1, (unsigned int)a2);
    case SYS_capget: {
        struct {
            unsigned int version;
            int pid;
        } *hdr = (void *)(unsigned long)a0;
        struct {
            unsigned int effective;
            unsigned int permitted;
            unsigned int inheritable;
        } *data = (void *)(unsigned long)a1;
        if (!hdr || !data) {
            return -EFAULT;
        }
        if (hdr->version != 0x20080522U) {
            hdr->version = 0x20080522U;
            return -EINVAL;
        }
        if (hdr->pid != 0 && hdr->pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        memset(data, 0, sizeof(*data) * 2);
        data[0].effective = 0xffffffffU;
        data[0].permitted = 0xffffffffU;
        data[0].inheritable = 0xffffffffU;
        return 0;
    }
    case SYS_capset: {
        struct {
            unsigned int version;
            int pid;
        } *hdr = (void *)(unsigned long)a0;
        if (!hdr || !a1) {
            return -EFAULT;
        }
        if (hdr->version != 0x20080522U) {
            return -EINVAL;
        }
        return 0;
    }
    case SYS_personality: {
        static unsigned long current;
        if (a0 == 0xffffffffUL) {
            return (long)current;
        }
        unsigned long old = current;
        current = (unsigned long)a0;
        return (long)old;
    }
    case SYS_prctl: {
        int option = (int)a0;
        switch (option) {
        case 15: {
            const char *name = (const char *)(unsigned long)a1;
            if (!name) {
                return -EFAULT;
            }
            memset(g_musl_prctl_name, 0, sizeof(g_musl_prctl_name));
            for (unsigned long i = 0; i < sizeof(g_musl_prctl_name) - 1 &&
                                     name[i]; i++) {
                g_musl_prctl_name[i] = name[i];
            }
            return 0;
        }
        case 16: {
            char *name = (char *)(unsigned long)a1;
            if (!name) {
                return -EFAULT;
            }
            memcpy(name, g_musl_prctl_name, sizeof(g_musl_prctl_name));
            return 0;
        }
        case 1:
        case 4:
        case 38:
            return 0;
        case 2: {
            int *sig = (int *)(unsigned long)a1;
            if (sig) {
                *sig = 0;
            }
            return 0;
        }
        case 3:
            return 1;
        case 39:
            return 0;
        default:
            return 0;
        }
    }
    case SYS_sched_getscheduler: {
        int pid = (int)a0;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        return g_musl_policy;
    }
    case SYS_sched_setscheduler: {
        int pid = (int)a0;
        int policy = (int)a1;
        const struct sched_param *param =
            (const struct sched_param *)(unsigned long)a2;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        if (!param || policy < 0) {
            return -EINVAL;
        }
        g_musl_policy = policy;
        g_musl_priority = param->sched_priority;
        return 0;
    }
    case SYS_sched_setparam: {
        int pid = (int)a0;
        const struct sched_param *param =
            (const struct sched_param *)(unsigned long)a1;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        if (!param) {
            return -EINVAL;
        }
        g_musl_priority = param->sched_priority;
        return 0;
    }
    case SYS_sched_getparam: {
        int pid = (int)a0;
        struct sched_param *param = (struct sched_param *)(unsigned long)a1;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        if (!param) {
            return -EFAULT;
        }
        memset(param, 0, sizeof(*param));
        param->sched_priority = g_musl_priority;
        return 0;
    }
    case SYS_sched_get_priority_max:
    case SYS_sched_get_priority_min: {
        int policy = (int)a0;
        if (policy == SCHED_FIFO || policy == SCHED_RR) {
            return nr == SYS_sched_get_priority_max ? 99 : 1;
        }
        return 0;
    }
    case SYS_sched_rr_get_interval: {
        int pid = (int)a0;
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        if (!ts) {
            return -EFAULT;
        }
        ts->tv_sec = 0;
        ts->tv_nsec = 1000000L;
        return 0;
    }
    case SYS_sched_setaffinity:
    case SYS_sched_getaffinity: {
        int pid = (int)a0;
        unsigned long len = (unsigned long)a1;
        unsigned long *mask = (unsigned long *)(unsigned long)a2;
        if (pid != 0 && pid != (int)oa_getpid()) {
            return -ESRCH;
        }
        if (len < sizeof(unsigned long) || !mask) {
            return -EINVAL;
        }
        if (nr == SYS_sched_getaffinity) {
            memset(mask, 0, len > 128 ? 128 : len);
            *mask = g_musl_affinity & 1UL;
            return 0;
        }
        if (*mask == 0) {
            return -EINVAL;
        }
        g_musl_affinity = 1UL;
        return 0;
    }
    case SYS_sched_setattr: {
        if (!a1 || a2 < 48) {
            return -EINVAL;
        }
        unsigned char *attr = (unsigned char *)(unsigned long)a1;
        unsigned int policy = 0;
        unsigned int priority = 0;
        memcpy(&policy, attr + 4, 4);
        memcpy(&priority, attr + 20, 4);
        if ((int)a0 != 0 && (int)a0 != (int)oa_getpid()) {
            return -ESRCH;
        }
        g_musl_policy = (int)policy;
        g_musl_priority = (int)priority;
        return 0;
    }
    case SYS_sched_getattr: {
        if (!a1 || a2 < 48) {
            return -EINVAL;
        }
        if ((int)a0 != 0 && (int)a0 != (int)oa_getpid()) {
            return -ESRCH;
        }
        unsigned char *attr = (unsigned char *)(unsigned long)a1;
        unsigned long cap = a2 > 128 ? 128 : a2;
        memset(attr, 0, cap);
        unsigned int size = (unsigned int)a2;
        unsigned int policy = (unsigned int)g_musl_policy;
        unsigned int priority = (unsigned int)g_musl_priority;
        memcpy(attr, &size, 4);
        memcpy(attr + 4, &policy, 4);
        memcpy(attr + 20, &priority, 4);
        return 0;
    }
    case SYS_sethostname:
    case SYS_setdomainname: {
        const char *name = (const char *)(unsigned long)a0;
        unsigned long len = (unsigned long)a1;
        if (!name) {
            return -EFAULT;
        }
        if (len > 63) {
            return -EINVAL;
        }
        char *dst = nr == SYS_sethostname ? g_musl_hostname
                                          : g_musl_domainname;
        memcpy(dst, name, len);
        dst[len] = 0;
        return 0;
    }
    case SYS_ioprio_get:
    case SYS_ioprio_set:
    case SYS_sync:
    case SYS_sync_file_range:
    case SYS_fadvise64:
    case SYS_readahead:
        return 0;
    case SYS_waitid:
        return musl_do_waitid((int)a0, (int)a1, (void *)(unsigned long)a2,
                              (int)a3, (void *)(unsigned long)a4);
    case SYS_adjtimex: {
        struct timex *tx = (struct timex *)(unsigned long)a0;
        if (!tx) {
            return -EFAULT;
        }
        struct timex copy;
        memcpy(&copy, tx, sizeof(copy));
        long rc = musl_do_adjtimex(&copy);
        if (rc >= 0) {
            memcpy(tx, &copy, sizeof(copy));
        }
        return rc;
    }
    case SYS_clock_adjtime: {
        int clk = (int)a0;
        struct timex *tx = (struct timex *)(unsigned long)a1;
        if (!tx) {
            return -EFAULT;
        }
        if (clk != CLOCK_REALTIME && clk != CLOCK_MONOTONIC &&
            clk != CLOCK_BOOTTIME) {
            return -EOPNOTSUPP;
        }
        struct timex copy;
        memcpy(&copy, tx, sizeof(copy));
        long rc = musl_do_adjtimex(&copy);
        if (rc >= 0) {
            memcpy(tx, &copy, sizeof(copy));
        }
        return rc;
    }
    case SYS_lookup_dcookie:
        return -ENOENT;
    case SYS_restart_syscall:
        return -EINTR;
    case SYS_futex_waitv:
        return musl_futex_waitv_impl(
            (const musl_futex_waitv_t *)(unsigned long)a0, (unsigned int)a1,
            (unsigned int)a2, (const struct timespec *)(unsigned long)a3,
            (int)a4);
    case SYS_process_madvise:
        return musl_process_madvise_impl(
            (int)a0, (const struct iovec *)(unsigned long)a1,
            (unsigned long)a2, (int)a3, (unsigned int)a4);
    case SYS_process_vm_readv:
        return musl_process_vm_copy(
            (long)a0, (const struct iovec *)(unsigned long)a1,
            (unsigned long)a2, (const struct iovec *)(unsigned long)a3,
            (unsigned long)a4, (unsigned long)a5, 0);
    case SYS_process_vm_writev:
        return musl_process_vm_copy(
            (long)a0, (const struct iovec *)(unsigned long)a1,
            (unsigned long)a2, (const struct iovec *)(unsigned long)a3,
            (unsigned long)a4, (unsigned long)a5, 1);
    case SYS_pidfd_open:
        return oa_pidfd_open((int)a0, (int)a1);
    case SYS_pidfd_send_signal:
        return oa_pidfd_send_signal((int)a0, (int)a1, (int)a3);
    case SYS_pidfd_getfd:
        return oa_pidfd_getfd((int)a0, (int)a1, (int)a2);
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
