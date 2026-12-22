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
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/times.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

/* Build-time UTC base for CLOCK_REALTIME: EL0 images have no RTC, so pair
 * the monotonic libuser tick source with the compilation timestamp, matching
 * the NSH runtime's historical clock semantics. */
static long long musl_days_from_civil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy =
        (153 * (m + (m > 2 ? (unsigned)-3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (long long)era * 146097 + (long long)doe - 719468;
}

static long long musl_realtime_base_sec(void) {
    static long long cached = -1;
    if (cached >= 0) {
        return cached;
    }
    const char *mon = __DATE__;
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int month = 1;
    for (int i = 0; i < 12; i++) {
        if (mon[0] == months[i * 3] && mon[1] == months[i * 3 + 1] &&
            mon[2] == months[i * 3 + 2]) {
            month = i + 1;
            break;
        }
    }
    int day = (mon[4] == ' ' ? 0 : mon[4] - '0') * 10 + (mon[5] - '0');
    int year = (mon[7] - '0') * 1000 + (mon[8] - '0') * 100 +
               (mon[9] - '0') * 10 + (mon[10] - '0');
    const char *tm = __TIME__;
    int hour = (tm[0] - '0') * 10 + (tm[1] - '0');
    int minute = (tm[3] - '0') * 10 + (tm[4] - '0');
    int second = (tm[6] - '0') * 10 + (tm[7] - '0');
    cached = musl_days_from_civil(year, (unsigned)month, (unsigned)day) *
                 86400LL +
             hour * 3600LL + minute * 60LL + second;
    return cached;
}

static int musl_is_realtime_clock(int clk) {
#ifdef CLOCK_REALTIME
    if (clk == CLOCK_REALTIME) {
        return 1;
    }
#endif
#ifdef CLOCK_REALTIME_COARSE
    if (clk == CLOCK_REALTIME_COARSE) {
        return 1;
    }
#endif
    return 0;
}

static long long g_musl_realtime_offset_ms;

long long musl_clock_ms_for(int clk) {
    long ms = oa_clock_ms();
    if (ms < 0) {
        return (long long)ms;
    }
    long long total = (long long)ms;
    if (musl_is_realtime_clock(clk)) {
        total += musl_realtime_base_sec() * 1000LL +
                 g_musl_realtime_offset_ms;
    }
    return total;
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


long musl_sys_proc(long nr, long a0, long a1, long a2, long a3,
                   long a4, long a5) {
    switch (nr) {
    case SYS_clock_gettime: {
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (!ts) {
            return -EFAULT;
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
        if (ts) {
            ts->tv_sec = 0;
            ts->tv_nsec = 1000000L;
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
        if (rem) {
            rem->tv_sec = 0;
            rem->tv_nsec = 0;
        }
        if (ms > 0) {
            long rc = oa_sleep_ms((unsigned long)ms);
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
        }
        return 0;
    }
    case SYS_clock_nanosleep: {
        int flags = (int)a1;
        const struct timespec *req =
            (const struct timespec *)(unsigned long)a2;
        struct timespec *rem = (struct timespec *)(unsigned long)a3;
        if (!req) {
            return -EFAULT;
        }
        if (req->tv_sec < 0 || req->tv_nsec < 0 ||
            req->tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        long long target = (long long)req->tv_sec * 1000LL +
                           (req->tv_nsec + 999999L) / 1000000L;
        long long ms = target;
        if (flags & 1) {
            long long now = musl_clock_ms_for((int)a0);
            if (now < 0) {
                return now;
            }
            ms = target - now;
        }
        if (rem) {
            rem->tv_sec = 0;
            rem->tv_nsec = 0;
        }
        if (ms > 0) {
            long rc = oa_sleep_ms((unsigned long)ms);
            if (rc < 0 && rc != -95 && rc != -38) {
                return rc;
            }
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
    case SYS_sched_setscheduler:
        return 0;
    case SYS_uname: {
        struct utsname *u = (struct utsname *)(unsigned long)a0;
        if (!u) {
            return -EFAULT;
        }
        memset(u, 0, sizeof(*u));
        const char *vals[5] = {"OS-Anything", "oa", "0.1", "0.1", "aarch64"};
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
            return oa_fork();
        }
        return -ENOSYS;
    case SYS_wait4: {
        int options = (int)a2;
        return oa_waitpid((long)a0, (int *)(unsigned long)a1,
                          (options & 1) != 0);
    }
    case SYS_execve:
        return oa_execve((const char *)(unsigned long)a0,
                         (char *const *)(unsigned long)a1,
                         (char *const *)(unsigned long)a2);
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
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
