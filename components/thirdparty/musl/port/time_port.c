/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Minimal musl time/sleep adaptation built on libuser's timer ticks and
 * timed futex wait.  The kernel timer currently runs at 4 Hz, so clock
 * resolution is 250 ms.
 */

#include <errno.h>
#include <sched.h>
#include <time.h>
#include <sys/time.h>
#include <unistd.h>

#include "libuser.h"

static int oa_timespec_ms(const struct timespec *ts,
                          unsigned long long *ms_out) {
    if (!ts || ts->tv_sec < 0 || ts->tv_nsec < 0 ||
        ts->tv_nsec >= 1000000000L) {
        return EINVAL;
    }
    unsigned long long sec = (unsigned long long)ts->tv_sec;
    unsigned long long nsec = (unsigned long long)ts->tv_nsec;
    *ms_out = sec * 1000ULL + (nsec + 999999ULL) / 1000000ULL;
    return 0;
}

int __clock_gettime(clockid_t clk, struct timespec *ts) {
    (void)clk;
    if (!ts) {
        errno = EINVAL;
        return -1;
    }
    long ms = oa_clock_ms();
    if (ms < 0) {
        errno = (int)-ms;
        return -1;
    }
    ts->tv_sec = (time_t)(ms / 1000);
    ts->tv_nsec = (long)(ms % 1000) * 1000000L;
    return 0;
}

int clock_gettime(clockid_t clk, struct timespec *ts) {
    return __clock_gettime(clk, ts);
}

int clock_getres(clockid_t clk, struct timespec *ts) {
    (void)clk;
    if (ts) {
        ts->tv_sec = 0;
        ts->tv_nsec = 250000000L;
    }
    return 0;
}

int clock_settime(clockid_t clk, const struct timespec *ts) {
    (void)clk;
    (void)ts;
    errno = EPERM;
    return -1;
}

time_t time(time_t *out) {
    struct timespec ts;
    if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
        return (time_t)-1;
    }
    if (out) {
        *out = ts.tv_sec;
    }
    return ts.tv_sec;
}

int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    if (tv) {
        struct timespec ts;
        if (clock_gettime(CLOCK_REALTIME, &ts) != 0) {
            return -1;
        }
        tv->tv_sec = ts.tv_sec;
        tv->tv_usec = ts.tv_nsec / 1000L;
    }
    return 0;
}

int nanosleep(const struct timespec *req, struct timespec *rem) {
    unsigned long long ms = 0;
    int rc = oa_timespec_ms(req, &ms);
    if (rc != 0) {
        errno = rc;
        return -1;
    }
    if (rem) {
        rem->tv_sec = 0;
        rem->tv_nsec = 0;
    }
    if (ms == 0) {
        return 0;
    }
    static int sleep_word;
    long wrc = oa_futex_wait_timeout(&sleep_word, 0,
                                     (unsigned long)ms);
    if (wrc == -95 || wrc == -38) {
        /* Backends without timed futex support fall back to no-op. */
        return 0;
    }
    return 0;
}

int clock_nanosleep(clockid_t clk, int flags, const struct timespec *req,
                    struct timespec *rem) {
    if (flags & TIMER_ABSTIME) {
        struct timespec now;
        if (clock_gettime(clk, &now) != 0) {
            return errno;
        }
        struct timespec rel;
        rel.tv_sec = req->tv_sec - now.tv_sec;
        rel.tv_nsec = req->tv_nsec - now.tv_nsec;
        if (rel.tv_nsec < 0) {
            rel.tv_sec--;
            rel.tv_nsec += 1000000000L;
        }
        if (rel.tv_sec < 0) {
            rel.tv_sec = 0;
            rel.tv_nsec = 0;
        }
        return nanosleep(&rel, rem) == 0 ? 0 : errno;
    }
    return nanosleep(req, rem) == 0 ? 0 : errno;
}

unsigned sleep(unsigned seconds) {
    struct timespec req;
    req.tv_sec = (time_t)seconds;
    req.tv_nsec = 0;
    (void)nanosleep(&req, 0);
    return 0;
}

int usleep(useconds_t usec) {
    struct timespec req;
    req.tv_sec = (time_t)(usec / 1000000UL);
    req.tv_nsec = (long)((usec % 1000000UL) * 1000UL);
    return nanosleep(&req, 0);
}

int sched_yield(void) {
    return 0;
}
