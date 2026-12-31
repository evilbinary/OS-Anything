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
#include "libuser_fd.h"
#include "musl_internal.h"

static int musl_cpu_clock_class(int clk) {
    if (clk == CLOCK_PROCESS_CPUTIME_ID) {
        return 1;
    }
    if (clk == CLOCK_THREAD_CPUTIME_ID) {
        return 2;
    }
    if (clk < 0) {
        long long v = (long long)clk;
        if ((v - 2) % 8 == 0) {
            long long pid = -((v - 2) / 8) - 1;
            if (pid >= 0) {
                return 1;
            }
        }
        if ((v - 6) % 8 == 0) {
            long long tid = -((v - 6) / 8) - 1;
            if (tid > 0) {
                return 2;
            }
        }
    }
    return 0;
}

long long musl_clock_ms_for(int clk) {
    int cls = musl_cpu_clock_class(clk);
    if (cls != 0) {
        long long now = oa_clock_ms();
        if (now < 0) {
            return now;
        }
        extern long long __oa_musl_cpu_clock_ms(int cls);
        return __oa_musl_cpu_clock_ms(cls);
    }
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

unsigned long long __oa_musl_memlock_cur(void) {
    musl_rlimits_init();
    return (unsigned long long)g_musl_rlimits[RLIMIT_MEMLOCK].rlim_cur;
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
static unsigned int g_musl_uid;
static unsigned int g_musl_euid;
static unsigned int g_musl_suid;
static unsigned int g_musl_gid;
static unsigned int g_musl_egid;
static unsigned int g_musl_sgid;

unsigned int __oa_musl_euid(void) {
    return g_musl_euid;
}

#define OA_MUSL_SCHED_SLOTS 128
#define OA_MUSL_SCHED_MAGIC 0x44454853U
typedef struct {
    int id;
    int owner_pid;
    int policy;
    int priority;
    long long start_ms;
} musl_sched_entry_t;

typedef struct {
    volatile unsigned int magic;
    volatile int owner_pgid;
    volatile int lock;
    musl_sched_entry_t entries[OA_MUSL_SCHED_SLOTS];
} musl_sched_shared_t;

static musl_sched_shared_t *g_musl_sched_shared;
static musl_sched_shared_t g_musl_sched_local;
static long long g_musl_proc_start_ms;
static int g_musl_proc_start_pid;

static musl_sched_entry_t *musl_sched_find(int id);
static musl_sched_entry_t *musl_sched_alloc(int id, int owner_pid,
                                            int policy, int priority);

static musl_sched_shared_t *musl_sched_state(void) {
    if (g_musl_sched_shared) {
        return g_musl_sched_shared;
    }
    musl_sched_shared_t *st = 0;
    long fd = oa_open("/tmp/.oa_sched_state",
                      OA_O_CREAT | OA_O_RDWR, 0600);
    if (fd >= 0) {
        oa_stat_t sb;
        if (oa_fstat((int)fd, &sb) == 0 &&
            sb.size < sizeof(musl_sched_shared_t)) {
            (void)oa_ftruncate((int)fd, sizeof(musl_sched_shared_t));
        }
        long addr = oa_mmap_shared((int)fd, sizeof(musl_sched_shared_t), 0,
                                   OA_PROT_READ | OA_PROT_WRITE);
        (void)oa_close((int)fd);
        if (addr > 0) {
            st = (musl_sched_shared_t *)(unsigned long)addr;
        }
    }
    if (!st) {
        st = &g_musl_sched_local;
    }
    int pgid = (int)oa_getpgid(0);
    if (pgid <= 0) {
        pgid = (int)oa_getpid();
    }
    if (__atomic_load_n(&st->magic, __ATOMIC_ACQUIRE) !=
            OA_MUSL_SCHED_MAGIC ||
        __atomic_load_n(&st->owner_pgid, __ATOMIC_ACQUIRE) != pgid) {
        unsigned char *raw = (unsigned char *)st;
        for (unsigned long i = sizeof(st->magic) + sizeof(st->owner_pgid) +
                                   sizeof(st->lock);
             i < sizeof(*st); i++) {
            raw[i] = 0;
        }
        __atomic_store_n(&st->owner_pgid, pgid, __ATOMIC_RELEASE);
        __atomic_store_n(&st->magic, OA_MUSL_SCHED_MAGIC, __ATOMIC_RELEASE);
    }
    g_musl_sched_shared = st;
    return st;
}

long long __oa_musl_cpu_clock_ms(int cls) {
    long long now = oa_clock_ms();
    if (now < 0) {
        return now;
    }
    if (cls == 1) {
        int pid = (int)oa_getpid();
        if (g_musl_proc_start_pid != pid || g_musl_proc_start_ms <= 0) {
            g_musl_proc_start_pid = pid;
            g_musl_proc_start_ms = now;
        }
        long long delta = now - g_musl_proc_start_ms;
        return delta < 0 ? 0 : delta;
    }
    int tid = (int)oa_gettid();
    musl_sched_entry_t *e = musl_sched_find(tid);
    if (!e) {
        e = musl_sched_alloc(tid, (int)oa_getpid(), g_musl_policy,
                             g_musl_priority);
    }
    if (!e) {
        return 0;
    }
    if (e->start_ms <= 0) {
        e->start_ms = now;
    }
    long long delta = now - e->start_ms;
    return delta < 0 ? 0 : delta;
}

static musl_sched_entry_t *musl_sched_find(int id) {
    if (id <= 0) {
        return 0;
    }
    musl_sched_shared_t *st = musl_sched_state();
    for (int i = 0; i < OA_MUSL_SCHED_SLOTS; i++) {
        if (st->entries[i].id == id) {
            return &st->entries[i];
        }
    }
    return 0;
}

static musl_sched_entry_t *musl_sched_alloc(int id, int owner_pid,
                                            int policy, int priority) {
    musl_sched_entry_t *existing = musl_sched_find(id);
    if (existing) {
        return existing;
    }
    musl_sched_shared_t *st = musl_sched_state();
    for (int i = 0; i < OA_MUSL_SCHED_SLOTS; i++) {
        if (st->entries[i].id == 0) {
            st->entries[i].owner_pid = owner_pid;
            st->entries[i].policy = policy;
            st->entries[i].priority = priority;
            st->entries[i].start_ms = 0;
            __atomic_store_n(&st->entries[i].id, id, __ATOMIC_RELEASE);
            return &st->entries[i];
        }
    }
    return 0;
}

static void musl_sched_propagate(int owner_pid, int policy, int priority,
                                 int update_policy) {
    if (owner_pid <= 0) {
        return;
    }
    musl_sched_shared_t *st = musl_sched_state();
    for (int i = 0; i < OA_MUSL_SCHED_SLOTS; i++) {
        if (st->entries[i].id == 0 ||
            st->entries[i].owner_pid != owner_pid) {
            continue;
        }
        if (update_policy) {
            st->entries[i].policy = policy;
        }
        st->entries[i].priority = priority;
    }
}

static int musl_sched_id(long pid) {
    if (pid == 0) {
        return (int)oa_getpid();
    }
    return (int)pid;
}

static musl_sched_entry_t *musl_sched_default_entry(int id) {
    int policy = g_musl_policy;
    int priority = 0;
    int cur_pid = (int)oa_getpid();
    int cur_tid = (int)oa_gettid();
    musl_sched_entry_t *pe = musl_sched_find(cur_pid);
    if (pe) {
        policy = pe->policy;
        priority = pe->priority;
    }
    int owner = (id == cur_tid || id == cur_pid) ? cur_pid : id;
    return musl_sched_alloc(id, owner, policy, priority);
}

static int musl_sched_target_exists(int id) {
    if (id <= 0) {
        return 0;
    }
    int cur_pid = (int)oa_getpid();
    int cur_tid = (int)oa_gettid();
    if (id == cur_pid || id == cur_tid) {
        return 1;
    }
    if (musl_sched_find(id)) {
        return 1;
    }
    if (oa_tkill(id, 0) == 0) {
        return 1;
    }
    return oa_kill(id, 0) == 0;
}

void __oa_musl_thread_register(int tid) {
    if (tid <= 0) {
        return;
    }
    int cur_tid = (int)oa_gettid();
    musl_sched_entry_t *parent = musl_sched_find(cur_tid);
    if (!parent) {
        parent = musl_sched_find((int)oa_getpid());
    }
    int policy = parent ? parent->policy : g_musl_policy;
    int priority = parent ? parent->priority : g_musl_priority;
    musl_sched_entry_t *e = musl_sched_alloc(tid, (int)oa_getpid(),
                                             policy, priority);
    if (e) {
        e->owner_pid = (int)oa_getpid();
        e->start_ms = oa_clock_ms();
    }
}

#ifndef SCHED_SPORADIC
#define SCHED_SPORADIC 7
#endif
#define OA_SCHED_MAGIC 0x53434844
#define OA_SCHED_SS_REPL_MAX 5

struct oa_sched_param_ext {
    int priority;
    int low_priority;
    long repl_sec;
    long repl_nsec;
    long budget_sec;
    long budget_nsec;
    int max_repl;
    int magic;
};

static int musl_sched_policy_valid(int policy) {
    return policy == SCHED_OTHER || policy == SCHED_FIFO ||
           policy == SCHED_RR || policy == SCHED_SPORADIC;
}

static int musl_sched_priority_valid(int policy, int priority) {
    if (policy == SCHED_FIFO || policy == SCHED_RR) {
        return priority >= 1 && priority <= 99;
    }
    if (policy == SCHED_SPORADIC) {
        return priority >= 0 && priority <= 99;
    }
    if (policy == SCHED_OTHER) {
        return priority == 0;
    }
    return 0;
}

static int musl_ts_valid(long sec, long nsec) {
    return sec >= 0 && nsec >= 0 && nsec < 1000000000L;
}

static int musl_sched_extra_valid(const struct sched_param *param,
                                  int policy) {
    const struct oa_sched_param_ext *x =
        (const struct oa_sched_param_ext *)param;
    int strict = x->magic == OA_SCHED_MAGIC;
    if (policy != SCHED_SPORADIC && !strict) {
        return 1;
    }
    if (x->low_priority < 0 || x->low_priority > 99) {
        return 0;
    }
    if (!musl_ts_valid(x->repl_sec, x->repl_nsec) ||
        !musl_ts_valid(x->budget_sec, x->budget_nsec)) {
        return 0;
    }
    if ((x->repl_sec || x->repl_nsec || x->budget_sec ||
         x->budget_nsec) &&
        (x->repl_sec < x->budget_sec ||
         (x->repl_sec == x->budget_sec &&
          x->repl_nsec < x->budget_nsec))) {
        return 0;
    }
    if (x->max_repl < 1 || x->max_repl > OA_SCHED_SS_REPL_MAX) {
        return 0;
    }
    return 1;
}
#define OA_MUSL_TIMER_SLOTS 33
static int g_musl_timer_clock[OA_MUSL_TIMER_SLOTS];
static struct itimerval g_musl_itimer[3];
static int g_musl_itimer_id[3];
static long long g_musl_itimer_deadline[3];
static long long g_musl_itimer_interval[3];

static long long musl_tv_ms(long long sec, long long usec) {
    if (sec < 0 || usec < 0 || usec >= 1000000LL) {
        return -1;
    }
    return sec * 1000LL + (usec + 999LL) / 1000LL;
}

static void musl_ms_tv(long long ms, struct timeval *tv) {
    if (ms < 0) {
        ms = 0;
    }
    tv->tv_sec = (time_t)(ms / 1000LL);
    tv->tv_usec = (suseconds_t)((ms % 1000LL) * 1000LL);
}

static void musl_itimer_fill(int which, struct itimerval *out) {
    memset(out, 0, sizeof(*out));
    if (g_musl_itimer_id[which] <= 0) {
        return;
    }
    long long now = oa_clock_ms();
    long long left = g_musl_itimer_deadline[which] - now;
    if (left < 0) {
        left = 0;
    }
    musl_ms_tv(left, &out->it_value);
    musl_ms_tv(g_musl_itimer_interval[which], &out->it_interval);
}

static long musl_itimer_set(int which, const struct itimerval *in) {
    long long vms = musl_tv_ms((long long)in->it_value.tv_sec,
                               (long long)in->it_value.tv_usec);
    long long ims = musl_tv_ms((long long)in->it_interval.tv_sec,
                               (long long)in->it_interval.tv_usec);
    if (vms < 0 || ims < 0) {
        return -EINVAL;
    }
    static const int signs[3] = {SIGALRM, SIGVTALRM, SIGPROF};
    if (vms > 0 && g_musl_itimer_id[which] <= 0) {
        long id = oa_syscall6(OA_SYS_TIMER_CREATE, CLOCK_MONOTONIC, 0,
                              signs[which], 0, 0, 0);
        if (id < 0) {
            return id;
        }
        g_musl_itimer_id[which] = (int)id;
        if (id >= 1 && id < OA_MUSL_TIMER_SLOTS) {
            g_musl_timer_clock[id] = CLOCK_MONOTONIC + 1;
        }
    }
    int id = g_musl_itimer_id[which];
    if (id > 0) {
        int has_value = vms > 0;
        long long arm_vms = has_value ? vms : 0;
        if (has_value && arm_vms <= 0) {
            arm_vms = 1;
        }
        long long now = oa_clock_ms();
        long rc = oa_syscall6(OA_SYS_TIMER_SETTIME, id, 0, has_value,
                              arm_vms, ims, now);
        if (rc < 0) {
            return rc;
        }
        if (has_value) {
            g_musl_itimer_deadline[which] = now + vms;
            g_musl_itimer_interval[which] = ims;
            g_musl_itimer[which] = *in;
        } else {
            (void)oa_syscall6(OA_SYS_TIMER_DELETE, id, 0, 0, 0, 0, 0);
            if (id >= 1 && id < OA_MUSL_TIMER_SLOTS) {
                g_musl_timer_clock[id] = 0;
            }
            g_musl_itimer_id[which] = 0;
            g_musl_itimer_deadline[which] = 0;
            g_musl_itimer_interval[which] = 0;
            memset(&g_musl_itimer[which], 0, sizeof(g_musl_itimer[which]));
        }
    }
    return 0;
}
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
    long rc = oa_waitpid(target, &status,
                         options & (WNOHANG | WSTOPPED | WCONTINUED));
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
    if (musl_cpu_clock_class(clk) != 0) {
        return 1;
    }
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
    return musl_clock_valid(clk) && musl_cpu_clock_class(clk) == 0;
}

struct oa_musl_ksigevent {
    union sigval sigev_value;
    int sigev_signo;
    int sigev_notify;
    int sigev_tid;
};

static long long musl_ts_ms_ceil(long long sec, long long nsec) {
    if (sec > (0x7fffffffffffffffLL - 999LL) / 1000LL) {
        return 0x7fffffffffffffffLL;
    }
    if (sec < (-0x7fffffffffffffffLL) / 1000LL) {
        return -0x7fffffffffffffffLL;
    }
    return sec * 1000LL + (nsec + 999999LL) / 1000000LL;
}

static void musl_timer_fill_its(struct itimerspec *out,
                                const long long ms[2]) {
    long long value = ms[0] < 0 ? 0 : ms[0];
    long long interval = ms[1] < 0 ? 0 : ms[1];
    out->it_value.tv_sec = (time_t)(value / 1000LL);
    out->it_value.tv_nsec = (long)((value % 1000LL) * 1000000LL);
    out->it_interval.tv_sec = (time_t)(interval / 1000LL);
    out->it_interval.tv_nsec = (long)((interval % 1000LL) * 1000000LL);
}

static int musl_timer_id_valid(long id) {
    return id >= 1 && id < OA_MUSL_TIMER_SLOTS;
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
        return oa_yield();
    case SYS_uname: {
        struct utsname *u = (struct utsname *)(unsigned long)a0;
        if (!u) {
            return -EFAULT;
        }
        memset(u, 0, sizeof(*u));
        const char *vals[5] = {"OS-Anything", g_musl_hostname, "0.1", "0.1",
#if defined(__x86_64__) || defined(_M_X64)
                               "x86_64"};
#else
                               "aarch64"};
#endif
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
                for (int wi = 0; wi < 3; wi++) {
                    g_musl_itimer_id[wi] = 0;
                    g_musl_itimer_deadline[wi] = 0;
                    g_musl_itimer_interval[wi] = 0;
                }
                g_times_pid = 0;
                g_times_child_ticks = 0;
            }
            return rc;
        }
        return -ENOSYS;
    case SYS_wait4: {
        int options = (int)a2;
        long rc = oa_waitpid((long)a0, (int *)(unsigned long)a1,
                             options);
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
        return (long)g_musl_uid;
    case SYS_geteuid:
        return (long)g_musl_euid;
    case SYS_getgid:
        return (long)g_musl_gid;
    case SYS_getegid:
        return (long)g_musl_egid;
    case SYS_exit:
        __oa_musl_clear_child_tid();
        (void)oa_exit((int)(a0 & 0xff));
        return 0;
    case SYS_exit_group:
        oa_virtual_fds_close_all();
        (void)oa_exit_group((int)(a0 & 0xff));
        return 0;
    case SYS_setuid: {
        unsigned int v = (unsigned int)a0;
        if (g_musl_euid == 0) {
            g_musl_uid = v;
            g_musl_euid = v;
            g_musl_suid = v;
            (void)oa_set_euid_sync((long)v);
            return 0;
        }
        if (v == g_musl_uid || v == g_musl_suid) {
            g_musl_euid = v;
            (void)oa_set_euid_sync((long)v);
            return 0;
        }
        return -EPERM;
    }
    case SYS_setgid: {
        unsigned int v = (unsigned int)a0;
        if (g_musl_egid == 0) {
            g_musl_gid = v;
            g_musl_egid = v;
            g_musl_sgid = v;
            return 0;
        }
        if (v == g_musl_gid || v == g_musl_sgid) {
            g_musl_egid = v;
            return 0;
        }
        return -EPERM;
    }
    case SYS_setresuid: {
        long ru = (long)(int)a0;
        long eu = (long)(int)a1;
        long su = (long)(int)a2;
        unsigned int nr = ru < 0 ? g_musl_uid : (unsigned int)ru;
        unsigned int ne = eu < 0 ? g_musl_euid : (unsigned int)eu;
        unsigned int ns = su < 0 ? g_musl_suid : (unsigned int)su;
        if (g_musl_euid != 0) {
            unsigned int vals[3] = {g_musl_uid, g_musl_euid, g_musl_suid};
            int ok = 0;
            int want[3] = {nr == g_musl_uid, ne == g_musl_euid,
                           ns == g_musl_suid};
            if (ru < 0 && su < 0 &&
                (ne == g_musl_uid || ne == g_musl_euid || ne == g_musl_suid)) {
                ok = 1;
            }
            for (int i = 0; i < 3 && !ok; i++) {
                for (int j = 0; j < 3; j++) {
                    if (want[i] && vals[j] == (i == 0 ? nr : (i == 1 ? ne : ns))) {
                        ok = 1;
                        break;
                    }
                }
            }
            if (!ok) {
                return -EPERM;
            }
        }
        g_musl_uid = nr;
        g_musl_euid = ne;
        g_musl_suid = ns;
        (void)oa_set_euid_sync((long)ne);
        return 0;
    }
    case SYS_setresgid: {
        long rg = (long)(int)a0;
        long eg = (long)(int)a1;
        long sg = (long)(int)a2;
        unsigned int nr = rg < 0 ? g_musl_gid : (unsigned int)rg;
        unsigned int ne = eg < 0 ? g_musl_egid : (unsigned int)eg;
        unsigned int ns = sg < 0 ? g_musl_sgid : (unsigned int)sg;
        if (g_musl_egid != 0) {
            if (!((rg < 0 || nr == g_musl_gid) &&
                  (eg < 0 || ne == g_musl_gid || ne == g_musl_egid ||
                   ne == g_musl_sgid) &&
                  (sg < 0 || ns == g_musl_sgid))) {
                return -EPERM;
            }
        }
        g_musl_gid = nr;
        g_musl_egid = ne;
        g_musl_sgid = ns;
        return 0;
    }
    case SYS_setreuid: {
        long ru = (long)(int)a0;
        long eu = (long)(int)a1;
        if (g_musl_euid != 0) {
            unsigned int nr = ru < 0 ? g_musl_uid : (unsigned int)ru;
            unsigned int ne = eu < 0 ? g_musl_euid : (unsigned int)eu;
            if (!((ru < 0 || nr == g_musl_uid || nr == g_musl_euid) &&
                  (eu < 0 || ne == g_musl_uid || ne == g_musl_euid ||
                   ne == g_musl_suid))) {
                return -EPERM;
            }
        }
        if (a0 >= 0) {
            g_musl_uid = (unsigned int)a0;
        }
        if (a1 >= 0) {
            g_musl_euid = (unsigned int)a1;
            g_musl_suid = (unsigned int)a1;
        }
        (void)oa_set_euid_sync((long)g_musl_euid);
        return 0;
    }
    case SYS_setregid: {
        if (a0 >= 0) {
            g_musl_gid = (unsigned int)a0;
        }
        if (a1 >= 0) {
            g_musl_egid = (unsigned int)a1;
            g_musl_sgid = (unsigned int)a1;
        }
        return 0;
    }
    case SYS_setfsuid: {
        long old = (long)g_musl_euid;
        if (g_musl_euid == 0 || (long)a0 == (long)g_musl_uid ||
            (long)a0 == (long)g_musl_euid || (long)a0 == (long)g_musl_suid) {
            g_musl_euid = (unsigned int)a0;
            (void)oa_set_euid_sync((long)g_musl_euid);
        }
        return old;
    }
    case SYS_setfsgid: {
        long old = (long)g_musl_egid;
        if (g_musl_egid == 0 || (long)a0 == (long)g_musl_gid ||
            (long)a0 == (long)g_musl_egid || (long)a0 == (long)g_musl_sgid) {
            g_musl_egid = (unsigned int)a0;
        }
        return old;
    }
    case SYS_getresuid:
    case SYS_getresgid: {
        unsigned int *x = (unsigned int *)(unsigned long)a0;
        unsigned int *y = (unsigned int *)(unsigned long)a1;
        unsigned int *z = (unsigned int *)(unsigned long)a2;
        if (!x || !y || !z) {
            return -EFAULT;
        }
        if (nr == SYS_getresuid) {
            *x = g_musl_uid;
            *y = g_musl_euid;
            *z = g_musl_suid;
        } else {
            *x = g_musl_gid;
            *y = g_musl_egid;
            *z = g_musl_sgid;
        }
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
        musl_itimer_fill(which, out);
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
            musl_itimer_fill(which, old);
        }
        long rc = musl_itimer_set(which, in);
        return rc < 0 ? rc : 0;
    }
    case SYS_timer_create: {
        int clk = (int)a0;
        const struct oa_musl_ksigevent *sev =
            (const struct oa_musl_ksigevent *)(unsigned long)a1;
        int *out = (int *)(unsigned long)a2;
        if (!out) {
            return -EFAULT;
        }
        int notify = 0;
        int signo = SIGALRM;
        int tid = 0;
        if (sev) {
            notify = sev->sigev_notify;
            signo = sev->sigev_signo;
            tid = sev->sigev_tid;
        }
        long id = oa_syscall6(OA_SYS_TIMER_CREATE, clk, notify,
                              signo, tid, 0, 0);
        if (id < 0) {
            return id;
        }
        if (musl_timer_id_valid(id)) {
            g_musl_timer_clock[id] = clk + 1;
        }
        *out = (int)id;
        return 0;
    }
    case SYS_timer_settime: {
        long id = a0;
        int flags = (int)a1;
        const struct itimerspec *val =
            (const struct itimerspec *)(unsigned long)a2;
        struct itimerspec *old =
            (struct itimerspec *)(unsigned long)a3;
        if (!val) {
            return -EFAULT;
        }
        if ((flags & ~TIMER_ABSTIME) != 0) {
            return -EINVAL;
        }
        if (val->it_value.tv_sec < 0 || val->it_value.tv_nsec < 0 ||
            val->it_value.tv_nsec >= 1000000000L ||
            val->it_interval.tv_sec < 0 ||
            val->it_interval.tv_nsec < 0 ||
            val->it_interval.tv_nsec >= 1000000000L) {
            return -EINVAL;
        }
        int has_value = val->it_value.tv_sec != 0 ||
                        val->it_value.tv_nsec != 0;
        long long vms = has_value
                            ? musl_ts_ms_ceil(val->it_value.tv_sec,
                                             val->it_value.tv_nsec)
                            : 0;
        if (has_value && vms <= 0) {
            vms = 1;
        }
        int has_interval = val->it_interval.tv_sec != 0 ||
                           val->it_interval.tv_nsec != 0;
        long long ims = has_interval
                            ? musl_ts_ms_ceil(val->it_interval.tv_sec,
                                             val->it_interval.tv_nsec)
                            : 0;
        if (has_interval && ims <= 0) {
            ims = 1;
        }
        long long oldms[2] = {0, 0};
        if (old) {
            long rc = oa_syscall3(OA_SYS_TIMER_GETTIME, id,
                                  (long)oldms, 0);
            if (rc < 0) {
                return rc;
            }
        }
        int clk = CLOCK_REALTIME;
        if (musl_timer_id_valid(id) && g_musl_timer_clock[id] > 0) {
            clk = g_musl_timer_clock[id] - 1;
        }
        long long now_clock_ms = oa_clock_ms_for(clk);
        long rc = oa_syscall6(OA_SYS_TIMER_SETTIME, id,
                              (long)(flags & TIMER_ABSTIME),
                              (long)has_value, (long)vms, (long)ims,
                              (long)now_clock_ms);
        if (rc < 0) {
            return rc;
        }
        if (old) {
            musl_timer_fill_its(old, oldms);
        }
        return 0;
    }
    case SYS_timer_gettime: {
        long id = a0;
        struct itimerspec *out =
            (struct itimerspec *)(unsigned long)a1;
        if (!out) {
            return -EFAULT;
        }
        long long ms[2] = {0, 0};
        long rc = oa_syscall3(OA_SYS_TIMER_GETTIME, id, (long)ms, 0);
        if (rc < 0) {
            return rc;
        }
        musl_timer_fill_its(out, ms);
        return 0;
    }
    case SYS_timer_getoverrun:
        return oa_syscall(OA_SYS_TIMER_GETOVERRUN, a0);
    case SYS_timer_delete: {
        long rc = oa_syscall(OA_SYS_TIMER_DELETE, a0);
        if (rc == 0 && musl_timer_id_valid(a0)) {
            g_musl_timer_clock[a0] = 0;
        }
        return rc;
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
                           (ts->tv_nsec + 999999L) / 1000000L;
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
        int target = musl_sched_id(a0);
        if (target <= 0) {
            return -ESRCH;
        }
        int cur_pid = (int)oa_getpid();
        int cur_tid = (int)oa_gettid();
        if (target == 1 && target != cur_pid && __oa_musl_euid() != 0) {
            return -EPERM;
        }
        if (target != cur_pid && target != cur_tid &&
            !musl_sched_target_exists(target)) {
            return -ESRCH;
        }
        musl_sched_entry_t *e = musl_sched_find(target);
        if (!e && target == cur_tid) {
            e = musl_sched_find(cur_pid);
        }
        return e ? e->policy : g_musl_policy;
    }
    case SYS_oa_thread_setscheduler:
    case SYS_sched_setscheduler: {
        int thread_only = (nr == SYS_oa_thread_setscheduler);
        int target = musl_sched_id(a0);
        int policy = (int)a1;
        const struct sched_param *param =
            (const struct sched_param *)(unsigned long)a2;
        if (target <= 0) {
            return -ESRCH;
        }
        if (!param) {
            return -EFAULT;
        }
        if (!musl_sched_policy_valid(policy) ||
            !musl_sched_priority_valid(policy, param->sched_priority) ||
            !musl_sched_extra_valid(param, policy)) {
            return -EINVAL;
        }
        int cur_pid = (int)oa_getpid();
        int cur_tid = (int)oa_gettid();
        if (target == 1 && target != cur_pid && target != cur_tid) {
            return -EPERM;
        }
        if (target != cur_pid && target != cur_tid &&
            !musl_sched_target_exists(target)) {
            return -ESRCH;
        }
        musl_sched_entry_t *e = musl_sched_find(target);
        if (!e) {
            e = musl_sched_default_entry(target);
        }
        if (!e) {
            return -EAGAIN;
        }
        if ((target == cur_pid || target == cur_tid) &&
            __oa_musl_euid() != 0 &&
            (policy == SCHED_FIFO || policy == SCHED_RR ||
             policy == SCHED_SPORADIC) &&
            (e->policy != policy ||
             param->sched_priority > e->priority)) {
            return -EPERM;
        }
        if (!thread_only && target != cur_pid &&
            target != cur_tid && oa_tkill(target, 0) == 0) {
            thread_only = 1;
        }
        e->policy = policy;
        e->priority = param->sched_priority;
        (void)oa_set_sched_priority(target, param->sched_priority);
        if (!thread_only &&
            (target == cur_pid ||
             (target != cur_tid && target != cur_pid))) {
            g_musl_policy = policy;
            g_musl_priority = param->sched_priority;
            musl_sched_propagate(target, policy, param->sched_priority, 1);
        }
        return 0;
    }
    case SYS_sched_setparam: {
        int target = musl_sched_id(a0);
        const struct sched_param *param =
            (const struct sched_param *)(unsigned long)a1;
        if (target <= 0) {
            return -ESRCH;
        }
        if (!param) {
            return -EFAULT;
        }
        int cur_pid = (int)oa_getpid();
        int cur_tid = (int)oa_gettid();
        if (target == 1 && target != cur_pid && target != cur_tid) {
            return -EPERM;
        }
        if (target != cur_pid && target != cur_tid &&
            !musl_sched_target_exists(target)) {
            return -ESRCH;
        }
        musl_sched_entry_t *e = musl_sched_find(target);
        if (!e) {
            e = musl_sched_default_entry(target);
        }
        if (!e ||
            !musl_sched_priority_valid(e->policy,
                                       param->sched_priority) ||
            !musl_sched_extra_valid(param, e->policy)) {
            return -EINVAL;
        }
        if ((target == cur_pid || target == cur_tid) &&
            __oa_musl_euid() != 0 &&
            param->sched_priority > e->priority) {
            return -EPERM;
        }
        int raised_other =
            target != cur_pid && target != cur_tid &&
            param->sched_priority > e->priority;
        e->priority = param->sched_priority;
        (void)oa_set_sched_priority(target, param->sched_priority);
        if (target == cur_pid ||
            (target != cur_tid && target != cur_pid)) {
            g_musl_priority = param->sched_priority;
            musl_sched_propagate(target, e->policy,
                                 param->sched_priority, 0);
        }
        if (raised_other) {
            (void)oa_sleep_ms(10);
        }
        return 0;
    }
    case SYS_sched_getparam: {
        int target = musl_sched_id(a0);
        struct sched_param *param = (struct sched_param *)(unsigned long)a1;
        if (target <= 0) {
            return -ESRCH;
        }
        if (!param) {
            return -EFAULT;
        }
        int cur_pid = (int)oa_getpid();
        int cur_tid = (int)oa_gettid();
        if (target == 1 && target != cur_pid && __oa_musl_euid() != 0) {
            return -EPERM;
        }
        if (target != cur_pid && target != cur_tid &&
            !musl_sched_target_exists(target)) {
            return -ESRCH;
        }
        musl_sched_entry_t *e = musl_sched_find(target);
        if (!e && target == cur_tid) {
            e = musl_sched_find(cur_pid);
        }
        memset(param, 0, sizeof(*param));
        param->sched_priority = e ? e->priority : g_musl_priority;
        struct oa_sched_param_ext *x =
            (struct oa_sched_param_ext *)param;
        x->max_repl = OA_SCHED_SS_REPL_MAX;
        x->magic = OA_SCHED_MAGIC;
        return 0;
    }
    case SYS_sched_get_priority_max:
    case SYS_sched_get_priority_min: {
        int policy = (int)a0;
        if (policy == SCHED_FIFO || policy == SCHED_RR ||
            policy == SCHED_SPORADIC) {
            return nr == SYS_sched_get_priority_max ? 99 : 1;
        }
        if (policy == SCHED_OTHER) {
            return 0;
        }
        return -EINVAL;
    }
    case SYS_sched_rr_get_interval: {
        int pid = (int)a0;
        int target = pid == 0 ? (int)oa_getpid() : pid;
        struct timespec *ts = (struct timespec *)(unsigned long)a1;
        if (target == 1 && target != (int)oa_getpid() &&
            __oa_musl_euid() != 0) {
            return -EPERM;
        }
        if (target != (int)oa_getpid() && !musl_sched_target_exists(target)) {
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
