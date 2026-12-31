/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Monolithic POSIX personality.  Registers anonymous memory-management and
 * file/descriptor handlers on mono.syscall.v1 using the per-process aspace
 * mmap region and the shared VFS ramfs core.
 */

#include "mono_posix.h"
#include "kernel.h"
#include "mono_syscall.h"
#include "aspace.h"
#include "context.h"
#include "pmm.h"
#include "loader.h"
#include "process_mt.h"
#include "signal_mt.h"
#include "thread.h"
#include "futex.h"
#include "usercopy.h"
#include "serial.h"
#include "string.h"
#include "runtime.h"
#include "vfs.h"
#include "posix_mmap.h"
#include "timer.h"
#include "irq.h"

#define OA_POSIX_EACCES (-13)
#define OA_POSIX_EBADF (-9)
#define OA_POSIX_E2BIG (-7)
#define OA_POSIX_ENOEXEC (-8)
#define OA_POSIX_EFAULT (-14)
#define OA_POSIX_EINVAL (-22)
#define OA_POSIX_ENOMEM (-12)
#define OA_POSIX_ENOTSUP (-95)
#define OA_POSIX_EAGAIN (-11)
#define OA_POSIX_ENAMETOOLONG (-36)
#define OA_POSIX_EPERM (-1)
#define OA_POSIX_ESRCH (-3)
#define OA_POSIX_EINTR (-4)
#define OA_POSIX_ENOMEM_FD (-24)

#define OA_POSIX_MAP_SHARED 0x01
#define OA_POSIX_MAP_PRIVATE 0x02
#define OA_POSIX_MAP_FIXED 0x10
#define OA_POSIX_MAP_ANONYMOUS 0x20
#define OA_POSIX_MAP_MAX 16

#define OA_POSIX_PAGE_SIZE 4096UL
#define OA_POSIX_BRK_BYTES (1024UL * 1024UL)
#define OA_POSIX_BRK_SLOTS 16
#define OA_POSIX_PATH_MAX 320
#define OA_POSIX_BIG_ALLOCS 48
#define OA_POSIX_EXEC_ARGS_MAX 8
#define OA_POSIX_EXEC_STR_MAX 96
#define OA_POSIX_EXEC_ELF_MAX (4UL * 1024UL * 1024UL)

typedef struct {
    void *ptr;
    unsigned long pages;
} mono_posix_big_alloc_t;

static mono_posix_big_alloc_t g_big_allocs[OA_POSIX_BIG_ALLOCS];
static char g_exec_argv[OA_POSIX_EXEC_ARGS_MAX][OA_POSIX_EXEC_STR_MAX];
static char g_exec_envp[OA_POSIX_EXEC_ARGS_MAX][OA_POSIX_EXEC_STR_MAX];

#if defined(__aarch64__)
extern const unsigned char oa_init_elf[] __attribute__((weak));
extern const unsigned long oa_init_elf_size __attribute__((weak));
#endif
int vfs_write_file(const char *path, const void *data, unsigned long len);

typedef struct {
    int pid;
    unsigned long base;
    unsigned long current;
    unsigned long limit;
} mono_posix_brk_t;

static mono_posix_brk_t g_brk_slots[OA_POSIX_BRK_SLOTS];

static int mono_posix_pid(void);

static int mono_posix_from_user(void) {
    oa_thread_info_t info;
    oa_tid_t tid = thread_current();
    if (tid <= 0 || thread_info(tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    return (info.flags & OA_THREAD_FLAG_USER) != 0;
}

static int mono_posix_copy_in(void *dst, long src, unsigned long len) {
    if (!dst || !src) {
        return OA_POSIX_EFAULT;
    }
    if (!mono_posix_from_user()) {
        const unsigned char *in = (const unsigned char *)(unsigned long)src;
        for (unsigned long i = 0; i < len; i++) {
            ((unsigned char *)dst)[i] = in[i];
        }
        return 0;
    }
    if (!user_range_ok((const void *)(unsigned long)src, len)) {
        return OA_POSIX_EFAULT;
    }
    if (copy_from_user(dst, (const void *)(unsigned long)src, len) != 0) {
        return OA_POSIX_EFAULT;
    }
    return 0;
}

static int mono_posix_copy_out(long dst, const void *src, unsigned long len) {
    if (!dst || !src) {
        return OA_POSIX_EFAULT;
    }
    if (!mono_posix_from_user()) {
        unsigned char *out = (unsigned char *)(unsigned long)dst;
        for (unsigned long i = 0; i < len; i++) {
            out[i] = ((const unsigned char *)src)[i];
        }
        return 0;
    }
    if (!user_range_ok((const void *)(unsigned long)dst, len)) {
        return OA_POSIX_EFAULT;
    }
    if (copy_to_user((void *)(unsigned long)dst, src, len) != 0) {
        return OA_POSIX_EFAULT;
    }
    return 0;
}

static int mono_posix_copy_path(char *dst, unsigned long cap, long src) {
    if (!dst || cap < 2 || !src) {
        return OA_POSIX_EINVAL;
    }
    if (mono_posix_from_user()) {
        for (unsigned long i = 0; i + 1 < cap; i++) {
            char c = 0;
            if (copy_from_user(&c,
                               (const void *)(unsigned long)(src + (long)i),
                               1) != 0) {
                return OA_POSIX_EFAULT;
            }
            dst[i] = c;
            if (c == 0) {
                return 0;
            }
        }
        dst[cap - 1] = 0;
        return OA_POSIX_ENAMETOOLONG;
    }
    const char *in = (const char *)(unsigned long)src;
    for (unsigned long i = 0; i + 1 < cap; i++) {
        dst[i] = in[i];
        if (in[i] == 0) {
            return 0;
        }
    }
    dst[cap - 1] = 0;
    return OA_POSIX_ENAMETOOLONG;
}

static oa_status_t mono_posix_mem_alloc(void *ctx, oa_u64_t size,
                                        oa_u64_t align, oa_u32_t flags,
                                        void **out) {
    (void)ctx;
    unsigned long page = pmm_page_size();
    if (page == 0) {
        page = OA_POSIX_PAGE_SIZE;
    }
    if (!out || size == 0) {
        return OA_EINVAL;
    }
    if (size <= page) {
        void *ptr = pmm_alloc();
        if (!ptr) {
            return OA_ENOMEM;
        }
        if (flags & OA_ALLOC_ZERO) {
            memset(ptr, 0, page);
        }
        *out = ptr;
        return OA_OK;
    }
    if (size > OA_POSIX_EXEC_ELF_MAX) {
        return OA_ENOMEM;
    }
    unsigned long pages = ((unsigned long)size + page - 1UL) / page;
    unsigned long align_pages = 1;
    if (align > page) {
        align_pages = ((unsigned long)align + page - 1UL) / page;
    }
    int slot = -1;
    for (int i = 0; i < OA_POSIX_BIG_ALLOCS; i++) {
        if (!g_big_allocs[i].ptr) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return OA_ENOMEM;
    }
    void *ptr = align_pages > 1
                    ? pmm_alloc_contiguous_aligned(pages, align_pages)
                    : pmm_alloc_contiguous(pages);
    if (!ptr) {
        return OA_ENOMEM;
    }
    if (flags & OA_ALLOC_ZERO) {
        memset(ptr, 0, pages * page);
    }
    g_big_allocs[slot].ptr = ptr;
    g_big_allocs[slot].pages = pages;
    *out = ptr;
    return OA_OK;
}

static void mono_posix_mem_free(void *ctx, void *ptr) {
    (void)ctx;
    if (!ptr) {
        return;
    }
    unsigned long page = pmm_page_size();
    if (page == 0) {
        page = OA_POSIX_PAGE_SIZE;
    }
    for (int i = 0; i < OA_POSIX_BIG_ALLOCS; i++) {
        if (g_big_allocs[i].ptr == ptr) {
            unsigned char *base = (unsigned char *)ptr;
            for (unsigned long n = 0; n < g_big_allocs[i].pages; n++) {
                pmm_free(base + n * page);
            }
            g_big_allocs[i].ptr = 0;
            g_big_allocs[i].pages = 0;
            return;
        }
    }
    pmm_free(ptr);
}

static void mono_posix_mem_release(void *ctx, void *ptr) {
    (void)ctx;
    if (ptr) {
        pmm_release_page((unsigned long)ptr);
    }
}

static const oa_mem_ops_t g_mono_posix_mem_ops = {
    .size = sizeof(oa_mem_ops_t),
    .alloc = mono_posix_mem_alloc,
    .free = mono_posix_mem_free,
    .release = mono_posix_mem_release,
};

/* VFS core resolves its node/fd-table allocator from runtime.v1's memory
 * iface.  monolithic kernel-pro does not instantiate runtime-kernel (it
 * depends on the legacy process.v1), so mono_posix_init() registers a
 * pmm-backed memory iface with runtime-core before vfs_init(). */
static oa_runtime_t g_mono_posix_runtime;
static oa_runtime_table_t g_mono_posix_caps;

static int mono_posix_align_len(long len, unsigned long *out) {
    if (len <= 0) {
        return OA_POSIX_EINVAL;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_USER_MMAP_SIZE) {
        return OA_POSIX_ENOMEM;
    }
    if (size > ~0UL - (OA_POSIX_PAGE_SIZE - 1UL)) {
        return OA_POSIX_ENOMEM;
    }
    size = (size + OA_POSIX_PAGE_SIZE - 1UL) & ~(OA_POSIX_PAGE_SIZE - 1UL);
    if (size > OA_USER_MMAP_SIZE) {
        return OA_POSIX_ENOMEM;
    }
    *out = size;
    return 0;
}

/* mmap semantics live in components/services/posix-mmap. */


#define OA_POSIX_TIMER_MAX 32

typedef struct {
    int used;
    int owner_pid;
    int clockid;
    int notify;
    int signo;
    int target_tid;
    int armed;
    int abs_realtime;
    int fired_once;
    int overrun;
    long long deadline_ms;
    long long interval_ms;
} mono_posix_timer_t;

static mono_posix_timer_t g_posix_timers[OA_POSIX_TIMER_MAX];
static unsigned long long g_timer_last_tick;

#define OA_POSIX_TRAMP_MAX 16
typedef struct {
    int used;
    int pid;
    unsigned long addr;
} mono_posix_tramp_t;

static mono_posix_tramp_t g_posix_tramps[OA_POSIX_TRAMP_MAX];

#define OA_POSIX_ASYNC_SLOTS 64
typedef struct {
    int used;
    int pid;
    int tid;
    unsigned char frame[OA_CONTEXT_FRAME_SIZE];
} mono_posix_async_saved_t;

static mono_posix_async_saved_t g_posix_async_saved[OA_POSIX_ASYNC_SLOTS];

static unsigned long mono_posix_tramp_for_pid(int pid) {
    for (int i = 0; i < OA_POSIX_TRAMP_MAX; i++) {
        if (g_posix_tramps[i].used && g_posix_tramps[i].pid == pid) {
            return g_posix_tramps[i].addr;
        }
    }
    return 0;
}

static void mono_posix_tramp_clear_pid(int pid) {
    for (int i = 0; i < OA_POSIX_TRAMP_MAX; i++) {
        if (g_posix_tramps[i].used && g_posix_tramps[i].pid == pid) {
            g_posix_tramps[i].used = 0;
            g_posix_tramps[i].pid = 0;
            g_posix_tramps[i].addr = 0;
        }
    }
    for (int i = 0; i < OA_POSIX_ASYNC_SLOTS; i++) {
        if (g_posix_async_saved[i].used &&
            g_posix_async_saved[i].pid == pid) {
            g_posix_async_saved[i].used = 0;
        }
    }
}

static void mono_posix_tramp_copy(int parent, int child) {
    unsigned long addr = mono_posix_tramp_for_pid(parent);
    if (!addr) {
        return;
    }
    for (int i = 0; i < OA_POSIX_TRAMP_MAX; i++) {
        if (!g_posix_tramps[i].used) {
            g_posix_tramps[i].used = 1;
            g_posix_tramps[i].pid = child;
            g_posix_tramps[i].addr = addr;
            return;
        }
    }
}

static long mono_posix_sig_trampoline(long addr, long a1, long a2,
                                      long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0 || addr == 0) {
        return OA_POSIX_EINVAL;
    }
    for (int i = 0; i < OA_POSIX_TRAMP_MAX; i++) {
        if (g_posix_tramps[i].used &&
            g_posix_tramps[i].pid == pid) {
            g_posix_tramps[i].addr = (unsigned long)addr;
            return 0;
        }
    }
    for (int i = 0; i < OA_POSIX_TRAMP_MAX; i++) {
        if (!g_posix_tramps[i].used) {
            g_posix_tramps[i].used = 1;
            g_posix_tramps[i].pid = pid;
            g_posix_tramps[i].addr = (unsigned long)addr;
            return 0;
        }
    }
    return OA_POSIX_ENOMEM;
}

static void mono_posix_try_all_inject(int skip_tid);

static void mono_posix_async_signal_tick(void *frame, int tid) {
    if (!frame || tid <= 0) {
        return;
    }
    mono_posix_try_all_inject(tid);
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return;
    }
    unsigned long addr = mono_posix_tramp_for_pid(pid);
    if (!addr) {
        return;
    }
    unsigned long *words = (unsigned long *)frame;
    unsigned long psr = words[32];
    if ((psr & 0xfUL) != 0) {
        return;
    }
    for (int i = 0; i < OA_POSIX_ASYNC_SLOTS; i++) {
        if (g_posix_async_saved[i].used &&
            g_posix_async_saved[i].tid == tid) {
            return;
        }
    }
    if (!signal_mt_thread_deliverable((signal_mt_tid_t)tid)) {
        return;
    }
    int slot = -1;
    for (int i = 0; i < OA_POSIX_ASYNC_SLOTS; i++) {
        if (!g_posix_async_saved[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return;
    }
    mono_posix_async_saved_t *s = &g_posix_async_saved[slot];
    const unsigned char *src = (const unsigned char *)frame;
    for (unsigned long i = 0; i < OA_CONTEXT_FRAME_SIZE; i++) {
        s->frame[i] = src[i];
    }
    s->used = 1;
    s->pid = pid;
    s->tid = tid;
    words = (unsigned long *)frame;
    words[31] = addr;
}

static void mono_posix_async_signal_frame(unsigned int irq, void *frame,
                                          void *arg) {
    (void)irq;
    (void)arg;
    int tid = (int)process_mt_thread_current();
    mono_posix_async_signal_tick(frame, tid);
}

static void mono_posix_try_inject_saved(int pid, int skip_tid) {
    if (pid <= 0) {
        return;
    }
    unsigned long addr = mono_posix_tramp_for_pid(pid);
    if (!addr) {
        return;
    }
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) != OA_THREAD_OK ||
            (int)info.tgid != pid ||
            info.state != OA_THREAD_STATE_RUNNABLE ||
            (int)tid == skip_tid) {
            continue;
        }
        int already = 0;
        for (int i = 0; i < OA_POSIX_ASYNC_SLOTS; i++) {
            if (g_posix_async_saved[i].used &&
                g_posix_async_saved[i].tid == (int)tid) {
                already = 1;
                break;
            }
        }
        if (already) {
            continue;
        }
        if (!signal_mt_thread_deliverable((signal_mt_tid_t)tid)) {
            continue;
        }
        void *frame = thread_frame(tid);
        if (!frame) {
            continue;
        }
        unsigned long *words = (unsigned long *)frame;
        if ((words[32] & 0xfUL) != 0) {
            continue;
        }
        int slot = -1;
        for (int i = 0; i < OA_POSIX_ASYNC_SLOTS; i++) {
            if (!g_posix_async_saved[i].used) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            return;
        }
        mono_posix_async_saved_t *s = &g_posix_async_saved[slot];
        const unsigned char *src = (const unsigned char *)frame;
        for (unsigned long i = 0; i < OA_CONTEXT_FRAME_SIZE; i++) {
            s->frame[i] = src[i];
        }
        s->used = 1;
        s->pid = pid;
        s->tid = (int)tid;
        words[31] = addr;
    }
}

static void mono_posix_try_all_inject(int skip_tid) {
    for (process_mt_pid_t p = process_mt_first(); p > 0;
         p = process_mt_next(p)) {
        mono_posix_try_inject_saved((int)p, skip_tid);
    }
}

static void mono_posix_async_signal_return(void *frame) {
    if (!frame) {
        return;
    }
    int tid = (int)process_mt_thread_current();
    if (tid <= 0) {
        return;
    }
    for (int i = 0; i < OA_POSIX_ASYNC_SLOTS; i++) {
        mono_posix_async_saved_t *s = &g_posix_async_saved[i];
        if (!s->used || s->tid != tid) {
            continue;
        }
        unsigned char *dst = (unsigned char *)frame;
        for (unsigned long k = 0; k < OA_CONTEXT_FRAME_SIZE; k++) {
            dst[k] = s->frame[k];
        }
        s->used = 0;
        return;
    }
}

static long mono_posix_async_signal_return_syscall(long a0, long a1,
                                                   long a2, long a3,
                                                   long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    mono_posix_async_signal_return(thread_frame(thread_current()));
    return 0;
}

static long long mono_posix_timer_now_ms(unsigned long long ticks) {
    unsigned int freq = timer_freq();
    if (freq == 0) {
        freq = 100;
    }
    return (long long)((ticks * 1000ULL) / freq);
}

static int mono_posix_timer_clock_valid(int clockid) {
    return clockid >= 0 && clockid <= 9;
}

static mono_posix_timer_t *mono_posix_timer_lookup(long id, int pid) {
    if (id <= 0 || id > OA_POSIX_TIMER_MAX) {
        return 0;
    }
    mono_posix_timer_t *t = &g_posix_timers[id - 1];
    if (!t->used || t->owner_pid != pid) {
        return 0;
    }
    return t;
}

static void mono_posix_wake_signal_threads(int pid, int sig) {
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) != OA_THREAD_OK ||
            (int)info.tgid != pid) {
            continue;
        }
        if (signal_mt_thread_is_blocked((signal_mt_tid_t)tid, sig)) {
            continue;
        }
        (void)futex_interrupt_tid((int)tid);
    }
}

static void mono_posix_timer_remove_pid(int pid) {
    for (int i = 0; i < OA_POSIX_TIMER_MAX; i++) {
        if (g_posix_timers[i].used &&
            g_posix_timers[i].owner_pid == pid) {
            g_posix_timers[i].used = 0;
        }
    }
}

static long mono_posix_timer_create(long clockid, long notify,
                                    long signo, long tid,
                                    long a4, long a5) {
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0 || !mono_posix_timer_clock_valid((int)clockid)) {
        return OA_POSIX_EINVAL;
    }
    if (notify != 0 && notify != 1 && notify != 4) {
        return OA_POSIX_EINVAL;
    }
    if ((notify == 0 || notify == 4) &&
        (signo <= 0 || signo >= 65)) {
        return OA_POSIX_EINVAL;
    }
    for (int i = 0; i < OA_POSIX_TIMER_MAX; i++) {
        mono_posix_timer_t *t = &g_posix_timers[i];
        if (t->used) {
            continue;
        }
        memset(&g_posix_timers[i], 0, sizeof(g_posix_timers[i]));
        t->used = 1;
        t->owner_pid = pid;
        t->clockid = (int)clockid;
        t->notify = (int)notify;
        t->signo = (int)signo;
        t->target_tid = (int)tid;
        return (long)(i + 1);
    }
    return OA_POSIX_EAGAIN;
}

static long mono_posix_timer_settime(long id, long flags, long has_value,
                                     long value_ms, long interval_ms,
                                     long now_clock_ms) {
    int pid = mono_posix_pid();
    mono_posix_timer_t *t = mono_posix_timer_lookup(id, pid);
    if (!t) {
        return OA_POSIX_EINVAL;
    }
    long long now_mono = mono_posix_timer_now_ms(timer_ticks());
    long long delay = (long long)value_ms;
    int abs_rt = 0;
    if ((flags & 1) != 0) {
        delay = (long long)value_ms - (long long)now_clock_ms;
        if (t->clockid == 0 || t->clockid == 5) {
            abs_rt = 1;
        }
    }
    t->interval_ms = (long long)interval_ms;
    t->abs_realtime = abs_rt;
    t->overrun = 0;
    t->fired_once = 0;
    if (!has_value) {
        t->armed = 0;
        t->deadline_ms = 0;
        return 0;
    }
    if (delay < 0) {
        delay = 0;
    }
    t->deadline_ms = now_mono + delay;
    t->armed = 1;
    return 0;
}

static long mono_posix_timer_gettime(long id, long out_ptr, long a2,
                                     long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!out_ptr) {
        return OA_POSIX_EFAULT;
    }
    int pid = mono_posix_pid();
    mono_posix_timer_t *t = mono_posix_timer_lookup(id, pid);
    if (!t) {
        return OA_POSIX_EINVAL;
    }
    long long out[2];
    out[0] = 0;
    out[1] = t->interval_ms;
    if (t->armed) {
        long long now = mono_posix_timer_now_ms(timer_ticks());
        if (t->deadline_ms > now) {
            out[0] = t->deadline_ms - now;
        }
    }
    int rc = mono_posix_copy_out(out_ptr, out, sizeof(out));
    return rc != 0 ? rc : 0;
}

static long mono_posix_timer_getoverrun(long id, long a1, long a2,
                                        long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    mono_posix_timer_t *t = mono_posix_timer_lookup(id, pid);
    if (!t) {
        return OA_POSIX_EINVAL;
    }
    return (long)t->overrun;
}

static long mono_posix_timer_delete(long id, long a1, long a2,
                                    long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    mono_posix_timer_t *t = mono_posix_timer_lookup(id, pid);
    if (!t) {
        return OA_POSIX_EINVAL;
    }
    memset(t, 0, sizeof(*t));
    return 0;
}

static long mono_posix_thread_interrupt(long tid, long a1, long a2,
                                        long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (tid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_thread_info_t info;
    if (thread_info((oa_tid_t)tid, &info) != OA_THREAD_OK) {
        return OA_POSIX_ESRCH;
    }
    (void)futex_cancel_tid((int)tid);
    return 0;
}

static long mono_posix_sigmask(long mask, long a1, long a2,
                               long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return signal_mt_process_set_blocked((signal_mt_pid_t)pid,
                                         (unsigned long)mask);
}

void mono_posix_timer_adjust_clock(long long delta_ms) {
    for (int i = 0; i < OA_POSIX_TIMER_MAX; i++) {
        mono_posix_timer_t *t = &g_posix_timers[i];
        if (t->used && t->armed && t->abs_realtime) {
            t->deadline_ms -= delta_ms;
        }
    }
}

void mono_posix_timer_tick(unsigned long long ticks);

static void mono_posix_timer_tick_handler(void *arg) {
    (void)arg;
    mono_posix_timer_tick(timer_ticks());
}

void mono_posix_timer_tick(unsigned long long ticks) {
    if (ticks == g_timer_last_tick) {
        return;
    }
    g_timer_last_tick = ticks;
    long long now = mono_posix_timer_now_ms(ticks);
    for (int i = 0; i < OA_POSIX_TIMER_MAX; i++) {
        mono_posix_timer_t *t = &g_posix_timers[i];
        if (!t->used || !t->armed || t->deadline_ms > now) {
            continue;
        }
        long long n = 1;
        if (t->interval_ms > 0) {
            long long behind = now - t->deadline_ms;
            n = 1 + behind / t->interval_ms;
            if (n < 1) {
                n = 1;
            }
            if (n > 1000000) {
                n = 1000000;
            }
            t->deadline_ms += n * t->interval_ms;
        } else {
            t->armed = 0;
        }
        if (!t->fired_once) {
            t->fired_once = 1;
            if (n > 1) {
                t->overrun += (int)(n - 1);
            }
        } else if (n <= 1000000) {
            t->overrun += (int)n;
        }
        if ((t->notify == 0 || t->notify == 4) && t->signo > 0) {
            if (t->notify == 4 && t->target_tid > 0) {
                oa_thread_info_t ti;
                if (thread_info((oa_tid_t)t->target_tid, &ti) ==
                        OA_THREAD_OK &&
                    (int)ti.tgid == t->owner_pid) {
                    if (!signal_mt_thread_is_blocked(
                            (signal_mt_tid_t)t->target_tid, t->signo)) {
                        (void)futex_interrupt_tid(t->target_tid);
                    }
                    (void)signal_mt_thread_send_info(
                        (signal_mt_tid_t)t->target_tid, t->signo, 0, -2, 0);
                    mono_posix_try_inject_saved(t->owner_pid, -1);
                }
            } else {
                if (signal_mt_process_deliverable(
                        (signal_mt_pid_t)t->owner_pid, t->signo)) {
                    mono_posix_wake_signal_threads(t->owner_pid, t->signo);
                }
                (void)signal_mt_process_send(
                    (signal_mt_pid_t)t->owner_pid, t->signo, 0);
            }
        }
    }
}

static void mono_posix_cleanup_process(process_mt_pid_t pid) {
    int target = (int)pid;
    mono_posix_timer_remove_pid(target);
    mono_posix_tramp_clear_pid(target);
    for (int i = 0; i < OA_POSIX_BRK_SLOTS; i++) {
        if (g_brk_slots[i].pid == target) {
            g_brk_slots[i].pid = 0;
            g_brk_slots[i].base = 0;
            g_brk_slots[i].current = 0;
            g_brk_slots[i].limit = 0;
        }
    }
    posix_mmap_cleanup(target);
    (void)vfs_process_cleanup(target);
}

static long mono_posix_mmap(long addr, long len, long prot_arg, long flags,
                            long fd, long off) {
    return posix_mmap_map(addr, len, prot_arg, flags, fd, off);
}

static long mono_posix_munmap(long addr, long len, long a2,
                              long a3, long a4, long a5) {
    return posix_mmap_munmap(addr, len, a2, a3, a4, a5);
}

static long mono_posix_msync(long addr, long len, long a2,
                             long a3, long a4, long a5) {
    return posix_mmap_msync(addr, len, a2, a3, a4, a5);
}

static long mono_posix_mprotect(long addr, long len, long prot_arg,
                                long a3, long a4, long a5) {
    return posix_mmap_mprotect(addr, len, prot_arg, a3, a4, a5);
}

static long mono_posix_brk(long addr, long a1, long a2,
                           long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    mono_posix_brk_t *slot = 0;
    for (int i = 0; i < OA_POSIX_BRK_SLOTS; i++) {
        if (g_brk_slots[i].pid == pid) {
            slot = &g_brk_slots[i];
            break;
        }
        if (g_brk_slots[i].pid == 0 && !slot) {
            slot = &g_brk_slots[i];
        }
    }
    if (!slot) {
        return OA_POSIX_EAGAIN;
    }
    if (slot->pid == 0) {
        unsigned long bytes = OA_POSIX_BRK_BYTES;
        if (bytes > OA_USER_MMAP_SIZE) {
            bytes = OA_USER_MMAP_SIZE;
        }
        bytes &= ~(OA_POSIX_PAGE_SIZE - 1UL);
        if (bytes == 0) {
            return OA_POSIX_ENOMEM;
        }
        unsigned long pages = bytes / OA_POSIX_PAGE_SIZE;
        unsigned long va = aspace_mmap_alloc(space, pages);
        if (!va) {
            return OA_POSIX_ENOMEM;
        }
        int rc = aspace_mmap_private(space, va, bytes);
        if (rc != 0) {
            (void)aspace_unmap(space, va, bytes);
            return (long)rc;
        }
        slot->pid = pid;
        slot->base = va;
        slot->current = va;
        slot->limit = va + bytes;
    }
    if (addr == 0) {
        return (long)slot->current;
    }
    unsigned long target = (unsigned long)addr;
    if (target < slot->base || target > slot->limit) {
        return (long)slot->current;
    }
    slot->current = target;
    return (long)slot->current;
}

static int mono_posix_pid(void) {
    return (int)process_mt_current();
}

static long mono_posix_open(long path, long flags, long mode,
                            long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_open_mode(pid, kpath, (int)flags, (unsigned int)mode);
}

static long mono_posix_console_read(long buf, long len) {
    if (len <= 0) {
        return 0;
    }
    char kbuf[128];
    unsigned long want = (unsigned long)len;
    if (want > sizeof(kbuf)) {
        want = sizeof(kbuf);
    }
    unsigned long got = 0;
    while (got < want) {
        int c = serial_getc();
        if (c < 0) {
            break;
        }
        kbuf[got++] = (char)c;
        if (c == '\n') {
            break;
        }
    }
    if (got == 0) {
        return OA_POSIX_EAGAIN;
    }
    int rc = mono_posix_copy_out(buf, kbuf, got);
    return rc != 0 ? rc : (long)got;
}

static long mono_posix_read(long fd, long buf, long len,
                            long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len < 0) {
        return OA_POSIX_EINVAL;
    }
    if (len == 0) {
        return 0;
    }
    if (fd == 0) {
        return mono_posix_console_read(buf, len);
    }
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    if (!buf) {
        return OA_POSIX_EFAULT;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    if (mono_posix_from_user()) {
        if (!user_range_ok((const void *)(unsigned long)buf,
                           (unsigned long)len)) {
            return OA_POSIX_EFAULT;
        }
        char kbuf[256];
        long total = 0;
        while (total < len) {
            unsigned long chunk = (unsigned long)(len - total);
            if (chunk > sizeof(kbuf)) {
                chunk = sizeof(kbuf);
            }
            long n = vfs_read(pid, (int)fd, kbuf, chunk);
            if (n < 0) {
                return total > 0 ? total : n;
            }
            if (n == 0) {
                break;
            }
            int crc = mono_posix_copy_out(buf + total, kbuf,
                                          (unsigned long)n);
            if (crc != 0) {
                return total > 0 ? total : crc;
            }
            total += n;
            if ((unsigned long)n < chunk) {
                break;
            }
        }
        return total;
    }
    return vfs_read(pid, (int)fd, (void *)(unsigned long)buf,
                    (unsigned long)len);
}

static long mono_posix_write(long fd, long buf, long len,
                             long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len < 0) {
        return OA_POSIX_EINVAL;
    }
    if (len == 0) {
        return 0;
    }
    if (!buf) {
        return OA_POSIX_EFAULT;
    }
    if (fd == 1 || fd == 2) {
        char kbuf[128];
        long done = 0;
        while (done < len) {
            unsigned long chunk = (unsigned long)(len - done);
            if (chunk > sizeof(kbuf)) {
                chunk = sizeof(kbuf);
            }
            int rc = mono_posix_copy_in(kbuf, buf + done, chunk);
            if (rc != 0) {
                return rc;
            }
            serial_write(kbuf, chunk);
            done += (long)chunk;
        }
        return len;
    }
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kbuf[128];
    long total = 0;
    while (total < len) {
        unsigned long chunk = (unsigned long)(len - total);
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }
        int rc = mono_posix_copy_in(kbuf, buf + total, chunk);
        if (rc != 0) {
            return total > 0 ? total : rc;
        }
        long n = vfs_write(pid, (int)fd, kbuf, chunk);
        if (n < 0) {
            return total > 0 ? total : n;
        }
        total += n;
        if ((unsigned long)n < chunk) {
            break;
        }
    }
    return total;
}

static long mono_posix_close(long fd, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd >= 0 && fd <= 2) {
        return 0;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_close(pid, (int)fd);
}

static long mono_posix_lseek(long fd, long offset, long whence,
                             long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return (-29);
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_seek(pid, (int)fd, offset, (int)whence);
}

static long mono_posix_stat(long path, long out, long a2,
                            long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_vfs_stat_t st;
    rc = vfs_stat(pid, kpath, &st);
    if (rc < 0) {
        return rc;
    }
    rc = mono_posix_copy_out(out, &st, sizeof(st));
    return rc != 0 ? rc : 0;
}

static long mono_posix_fstat(long fd, long out, long a2,
                             long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_vfs_stat_t st;
    int rc = vfs_fstat(pid, (int)fd, &st);
    if (rc < 0) {
        return rc;
    }
    rc = mono_posix_copy_out(out, &st, sizeof(st));
    return rc != 0 ? rc : 0;
}

static long mono_posix_mkdir(long path, long mode, long a2,
                             long a3, long a4, long a5) {
    (void)mode;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_mkdir(pid, kpath);
}

static long mono_posix_unlink(long path, long a1, long a2,
                              long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_unlink(pid, kpath);
}

static long mono_posix_rmdir(long path, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_rmdir(pid, kpath);
}

static long mono_posix_getdents(long fd, long buf, long len,
                                long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3 || len <= 0) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    unsigned long entry = sizeof(oa_vfs_dirent_t);
    unsigned long total = 0;
    while (total + entry <= (unsigned long)len) {
        oa_vfs_dirent_t de;
        long rc = vfs_readdir(pid, (int)fd, &de);
        if (rc < 0) {
            return total > 0 ? (long)total : rc;
        }
        if (rc == 0) {
            break;
        }
        int crc = mono_posix_copy_out(buf + (long)total, &de, entry);
        if (crc != 0) {
            return total > 0 ? (long)total : crc;
        }
        total += entry;
    }
    return (long)total;
}

static long mono_posix_chdir(long path, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_chdir(pid, kpath);
}

static long mono_posix_getcwd(long buf, long len, long a2,
                              long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kbuf[OA_VFS_PATH_MAX];
    unsigned long cap = (unsigned long)len;
    if (cap > sizeof(kbuf)) {
        cap = sizeof(kbuf);
    }
    int rc = vfs_getcwd(pid, kbuf, cap);
    if (rc < 0) {
        return rc;
    }
    unsigned long n = 0;
    while (kbuf[n]) {
        n++;
    }
    rc = mono_posix_copy_out(buf, kbuf, n + 1);
    return rc != 0 ? rc : 0;
}

static long mono_posix_ftruncate(long fd, long len, long a2,
                                 long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3 || len < 0) {
        return fd < 3 ? OA_POSIX_EBADF : OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_ftruncate(pid, (int)fd, (unsigned long)len);
}

static long mono_posix_rename(long oldpath, long newpath, long a2,
                              long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char oldbuf[OA_POSIX_PATH_MAX];
    char newbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(oldbuf, sizeof(oldbuf), oldpath);
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_copy_path(newbuf, sizeof(newbuf), newpath);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_rename(pid, oldbuf, newbuf);
}

static unsigned long mono_posix_str_len(const char *s) {
    unsigned long n = 0;
    while (s && s[n]) {
        n++;
    }
    return n;
}

static int mono_posix_copy_user_string(char *dst, unsigned long cap,
                                       long src) {
    if (!dst || cap < 2 || !src) {
        return OA_POSIX_EFAULT;
    }
    for (unsigned long i = 0; i + 1 < cap; i++) {
        char c = 0;
        int rc = mono_posix_copy_in(&c, src + (long)i, 1);
        if (rc != 0) {
            return rc;
        }
        dst[i] = c;
        if (c == 0) {
            return 0;
        }
    }
    dst[cap - 1] = 0;
    return OA_POSIX_ENAMETOOLONG;
}

static int mono_posix_collect_strings(long vec,
                                      char dst[][OA_POSIX_EXEC_STR_MAX],
                                      int max) {
    if (!vec) {
        return 0;
    }
    for (int i = 0; i < max; i++) {
        unsigned long ptr = 0;
        int rc = mono_posix_copy_in(
            &ptr, vec + (long)((unsigned long)i * sizeof(unsigned long)),
            sizeof(ptr));
        if (rc != 0) {
            return rc;
        }
        if (ptr == 0) {
            return i;
        }
        rc = mono_posix_copy_user_string(dst[i], OA_POSIX_EXEC_STR_MAX,
                                         (long)ptr);
        if (rc != 0) {
            return rc;
        }
    }
    unsigned long extra = 0;
    int rc = mono_posix_copy_in(
        &extra, vec + (long)((unsigned long)max * sizeof(unsigned long)),
        sizeof(extra));
    if (rc != 0) {
        return rc;
    }
    return extra != 0 ? OA_POSIX_E2BIG : max;
}

static unsigned long mono_posix_build_user_args(unsigned long top, int argc,
                                                int envc,
                                                unsigned long *argv_out,
                                                unsigned long *envp_out) {
    if (!argv_out || !envp_out || top <= OA_USER_STACK_BASE) {
        return 0;
    }
    unsigned long ptr_bytes =
        ((unsigned long)argc + 1UL + (unsigned long)envc + 1UL) *
        sizeof(unsigned long);
    unsigned long str_bytes = 0;
    for (int i = 0; i < argc; i++) {
        str_bytes += mono_posix_str_len(g_exec_argv[i]) + 1UL;
    }
    for (int i = 0; i < envc; i++) {
        str_bytes += mono_posix_str_len(g_exec_envp[i]) + 1UL;
    }
    unsigned long total = ptr_bytes + str_bytes;
    if (total + 64UL > top - OA_USER_STACK_BASE) {
        return 0;
    }
    unsigned long sp = (top - total) & ~15UL;
    unsigned long *ptrs = (unsigned long *)sp;
    unsigned long addr = sp + ptr_bytes;
    for (int i = 0; i < argc; i++) {
        unsigned long len = mono_posix_str_len(g_exec_argv[i]) + 1UL;
        ptrs[i] = addr;
        memcpy((void *)addr, g_exec_argv[i], len);
        addr += len;
    }
    ptrs[argc] = 0;
    unsigned long *envs =
        (unsigned long *)(sp + (unsigned long)(argc + 1) * sizeof(unsigned long));
    for (int i = 0; i < envc; i++) {
        unsigned long len = mono_posix_str_len(g_exec_envp[i]) + 1UL;
        envs[i] = addr;
        memcpy((void *)addr, g_exec_envp[i], len);
        addr += len;
    }
    envs[envc] = 0;
    *argv_out = sp;
    *envp_out = (unsigned long)envs;
    return sp;
}

static void mono_posix_free_contig(void *buf, unsigned long size) {
    if (!buf) {
        return;
    }
    unsigned long page = pmm_page_size();
    if (page == 0) {
        page = OA_POSIX_PAGE_SIZE;
    }
    unsigned long pages = (size + page - 1UL) / page;
    unsigned char *base = (unsigned char *)buf;
    for (unsigned long i = 0; i < pages; i++) {
        pmm_free(base + i * page);
    }
}

static long mono_posix_execve(long path, long argv, long envp, long a3,
                              long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char pathbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc != 0) {
        return rc;
    }
    int argc = mono_posix_collect_strings(argv, g_exec_argv,
                                          OA_POSIX_EXEC_ARGS_MAX);
    if (argc < 0) {
        return argc;
    }
    int envc = mono_posix_collect_strings(envp, g_exec_envp,
                                          OA_POSIX_EXEC_ARGS_MAX);
    if (envc < 0) {
        return envc;
    }
    oa_tid_t tid = thread_current();
    void *frame = tid > 0 ? thread_frame(tid) : 0;
    if (!frame) {
        return OA_POSIX_EFAULT;
    }

    int fd = vfs_open(pid, pathbuf, OA_VFS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    oa_vfs_stat_t st;
    rc = vfs_fstat(pid, fd, &st);
    if (rc < 0) {
        (void)vfs_close(pid, fd);
        return rc;
    }
    if (st.type != OA_VFS_TYPE_FILE) {
        (void)vfs_close(pid, fd);
        return OA_POSIX_EACCES;
    }
    unsigned long size = st.size;
    if (size == 0 || size > OA_POSIX_EXEC_ELF_MAX) {
        (void)vfs_close(pid, fd);
        return OA_POSIX_ENOEXEC;
    }
    unsigned long page = pmm_page_size();
    if (page == 0) {
        page = OA_POSIX_PAGE_SIZE;
    }
    unsigned long pages = (size + page - 1UL) / page;
    unsigned char *buf = (unsigned char *)pmm_alloc_contiguous(pages);
    if (!buf) {
        (void)vfs_close(pid, fd);
        return OA_POSIX_ENOMEM;
    }
    unsigned long total = 0;
    while (total < size) {
        long n = vfs_read(pid, fd, buf + total, size - total);
        if (n <= 0) {
            (void)vfs_close(pid, fd);
            mono_posix_free_contig(buf, size);
            return n < 0 ? (int)n : OA_POSIX_ENOEXEC;
        }
        total += (unsigned long)n;
    }
    (void)vfs_close(pid, fd);

    oa_aspace_t old = aspace_current();
    oa_aspace_t space = aspace_create();
    if (!space) {
        mono_posix_free_contig(buf, size);
        return OA_POSIX_ENOMEM;
    }
    if (aspace_switch(space) != 0) {
        (void)aspace_destroy(space);
        mono_posix_free_contig(buf, size);
        return OA_POSIX_EINVAL;
    }
    oa_loaded_image_t image;
    rc = loader_load(buf, size, &image);
    mono_posix_free_contig(buf, size);
    if (rc != 0) {
        if (old) {
            (void)aspace_switch(old);
        }
        (void)aspace_destroy(space);
        return OA_POSIX_ENOEXEC;
    }
#if defined(__aarch64__)
    __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
#endif
    (void)aspace_protect_code(space);
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    unsigned long sp = mono_posix_build_user_args(
        OA_USER_STACK_BASE + OA_USER_REGION_SIZE, argc, envc,
        &argv_va, &envp_va);
    if (sp == 0) {
        if (old) {
            (void)aspace_switch(old);
        }
        (void)aspace_destroy(space);
        return OA_POSIX_ENOMEM;
    }
    mono_posix_timer_remove_pid(pid);
    (void)signal_mt_process_clear((signal_mt_pid_t)pid);
    if (process_mt_set_aspace(pid, space) != 0) {
        if (old) {
            (void)aspace_switch(old);
        }
        (void)aspace_destroy(space);
        return OA_POSIX_EINVAL;
    }
    (void)context_frame_set(frame, OA_CONTEXT_REG_ARG0,
                            (unsigned long)argc);
    (void)context_frame_set(frame, OA_CONTEXT_REG_ARG1, argv_va);
    (void)context_frame_set(frame, OA_CONTEXT_REG_ARG2, envp_va);
    (void)context_frame_set(frame, OA_CONTEXT_REG_FP, 0);
    (void)context_frame_set(frame, OA_CONTEXT_REG_LR, 0);
    (void)context_frame_set(frame, OA_CONTEXT_REG_PC, image.entry);
    (void)context_frame_set(frame, OA_CONTEXT_REG_PSR, 0);
    (void)context_frame_set(frame, OA_CONTEXT_REG_SP, sp);
    if (old) {
        posix_mmap_cleanup(pid);
        (void)aspace_destroy(old);
    }
    (void)process_mt_mark_exec((process_mt_pid_t)pid);
    return 0;
}

static long mono_posix_exec_take(long a0, long a1, long a2, long a3,
                                 long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    return pid > 0 ? (long)process_mt_take_exec((process_mt_pid_t)pid) : 0;
}

static long mono_posix_fork(long a0, long a1, long a2, long a3,
                            long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_aspace_t old = (oa_aspace_t)process_mt_aspace(pid);
    if (!old) {
        return OA_POSIX_EINVAL;
    }
    oa_aspace_t space = aspace_clone(old);
    if (!space) {
        return OA_POSIX_ENOMEM;
    }
    process_mt_pid_t child = process_mt_fork(pid, space);
    if (child <= 0) {
        (void)aspace_destroy(space);
        return child;
    }
    mono_posix_tramp_copy(pid, (int)child);
    for (int i = 0; i < OA_POSIX_BRK_SLOTS; i++) {
        if (g_brk_slots[i].pid != pid) {
            continue;
        }
        for (int k = 0; k < OA_POSIX_BRK_SLOTS; k++) {
            if (g_brk_slots[k].pid == 0) {
                g_brk_slots[k] = g_brk_slots[i];
                g_brk_slots[k].pid = (int)child;
                break;
            }
        }
        break;
    }
    int fd_map[OA_VFS_MAX_FDS];
    for (int i = 0; i < OA_VFS_MAX_FDS; i++) {
        fd_map[i] = -1;
    }
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        if (!vfs_fd_valid(pid, fd)) {
            continue;
        }
        long cfd = vfs_dup(pid, child, fd);
        if (cfd >= OA_VFS_FD_FIRST && cfd < OA_VFS_MAX_FDS) {
            fd_map[fd] = (int)cfd;
        }
    }
    (void)vfs_copy_cwd(pid, child);
    posix_mmap_fork_map(pid, (int)child, fd_map);
    (void)process_mt_set_result(child, 0);
    return (long)child;
}

static void mono_posix_force_kill(int target) {
    if (target <= 0) {
        return;
    }
    (void)futex_remove_pid(target);
    (void)process_mt_exit((process_mt_pid_t)target, -9);
}

static long mono_posix_kill(long pid, long sig, long a2, long a3,
                            long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (sig < 0 || sig > 64) {
        return OA_POSIX_EINVAL;
    }
    int sender = mono_posix_pid();
    if (pid > 0) {
        process_mt_info_t info;
        if (process_mt_info((process_mt_pid_t)pid, &info) != 0) {
            return OA_POSIX_ESRCH;
        }
        if (info.state == 3) {
            return OA_POSIX_ESRCH;
        }
        if (sig == 0) {
            return 0;
        }
        if (sig == 9) {
            mono_posix_force_kill((int)pid);
            return 0;
        }
        if (sig == 19) {
            return process_mt_stop_with_signal((process_mt_pid_t)pid,
                                               (int)sig) == 0
                       ? 0
                       : OA_POSIX_EINVAL;
        }
        if (sig == 18) {
            (void)process_mt_continue((process_mt_pid_t)pid);
        }
        if (signal_mt_process_deliverable((signal_mt_pid_t)pid, (int)sig)) {
            mono_posix_wake_signal_threads((int)pid, (int)sig);
        }
        int rc = signal_mt_process_send((signal_mt_pid_t)pid, (int)sig,
                                        sender);
        if (rc == 0) {
            mono_posix_try_inject_saved((int)pid, sender);
        }
        return rc;
    }
    int caller_pgid = process_mt_getpgid(sender > 0 ? sender : 0);
    process_mt_pid_t targets[256];
    int count = 0;
    for (process_mt_pid_t p = process_mt_first(); p > 0;
         p = process_mt_next(p)) {
        if (p == 1 && pid == -1) {
            continue;
        }
        int match = 0;
        if (pid == -1) {
            match = p != sender;
        } else {
            int want = pid == 0 ? caller_pgid : (int)(-pid);
            match = process_mt_getpgid(p) == want;
        }
        if (match && count < (int)(sizeof(targets) / sizeof(targets[0]))) {
            targets[count++] = p;
        }
    }
    if (count == 0) {
        return OA_POSIX_ESRCH;
    }
    if (sig == 0) {
        return 0;
    }
    for (int i = 0; i < count; i++) {
        if (sig == 9) {
            mono_posix_force_kill(targets[i]);
        } else if (sig == 19) {
            (void)process_mt_stop_with_signal(targets[i], (int)sig);
        } else if (sig == 18) {
            (void)process_mt_continue(targets[i]);
            if (signal_mt_process_deliverable(targets[i], (int)sig)) {
                mono_posix_wake_signal_threads(targets[i], (int)sig);
            }
            (void)signal_mt_process_send(targets[i], (int)sig, sender);
            mono_posix_try_inject_saved(targets[i], sender);
        } else if (targets[i] == sender) {
            (void)signal_mt_process_send(targets[i], (int)sig, sender);
        } else {
            if (signal_mt_process_deliverable(targets[i], (int)sig)) {
                mono_posix_wake_signal_threads(targets[i], (int)sig);
            }
            (void)signal_mt_process_send(targets[i], (int)sig, sender);
            mono_posix_try_inject_saved(targets[i], sender);
        }
    }
    if (sig == 9) {
        (void)process_mt_reap_orphans();
    }
    return 0;
}

static long mono_posix_setpgid(long pid, long pgid, long a2,
                               long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_setpgid((process_mt_pid_t)pid,
                                    (process_mt_pid_t)pgid);
}

static long mono_posix_getpgid(long pid, long a1, long a2,
                               long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_getpgid((process_mt_pid_t)pid);
}

static long mono_posix_setsid(long a0, long a1, long a2,
                              long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_setsid(process_mt_current());
}

static long mono_posix_getsid(long pid, long a1, long a2,
                              long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_getsid((process_mt_pid_t)pid);
}

static long mono_posix_signal_take(long mask, long a1, long a2, long a3,
                                   long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return 0;
    }
    int sig = 0;
    int sender = 0;
    int code = 0;
    long long value = 0;
    process_mt_tid_t tid = process_mt_thread_current();
    if (tid > 0) {
        (void)signal_mt_thread_take_mask((signal_mt_tid_t)tid,
                                         (unsigned long)mask, &sig, &sender);
    }
    if (sig <= 0 &&
        (signal_mt_process_take_info((signal_mt_pid_t)pid,
                                     (unsigned long)mask, &sig, &sender,
                                     &code, &value) != 0 ||
         sig <= 0)) {
        return 0;
    }
    return ((long)(unsigned int)sender << 8) | (long)(sig & 0xff);
}

typedef struct {
    int signo;
    int err;
    int code;
    int reserved0;
    int pid;
    unsigned int uid;
    void *value;
    unsigned char reserved[96];
} mono_siginfo_t;

static long mono_posix_signal_take_info(long mask, long out_ptr, long a2,
                                        long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!out_ptr) {
        return OA_POSIX_EFAULT;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return 0;
    }
    int sig = 0;
    int sender = 0;
    int code = 0;
    long long value = 0;
    process_mt_tid_t tid = process_mt_thread_current();
    if (tid > 0) {
        (void)signal_mt_thread_take_info_mask((signal_mt_tid_t)tid,
                                              (unsigned long)mask, &sig,
                                              &sender, &code, &value);
    }
    if (sig <= 0) {
        if (signal_mt_process_take_info((signal_mt_pid_t)pid,
                                        (unsigned long)mask, &sig, &sender,
                                        &code, &value) != 0 ||
            sig <= 0) {
            return 0;
        }
    }
    mono_siginfo_t info;
    memset(&info, 0, sizeof(info));
    info.signo = sig;
    info.err = 0;
    info.code = code;
    info.pid = sender;
    info.uid = 0;
    info.value = (void *)(unsigned long)value;
    int rc = mono_posix_copy_out(out_ptr, &info, sizeof(info));
    return rc != 0 ? rc : sig;
}

void mono_posix_prepare_call(void) {
    int pid = mono_posix_pid();
    if (pid > 0) {
        vfs_set_caller_uid(process_mt_uid((process_mt_pid_t)pid));
    }
}

static long mono_posix_set_euid(long uid, long a1, long a2, long a3,
                                long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    (void)process_mt_set_uid((process_mt_pid_t)pid, (unsigned int)uid);
    vfs_set_caller_uid((unsigned int)uid);
    return 0;
}

static long mono_posix_set_priority(long target, long priority, long a2,
                                    long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_mt_set_sched_priority((int)target, (int)priority);
}

static long mono_posix_set_nocldwait(long on, long a1, long a2,
                                     long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return process_mt_set_nocldwait((process_mt_pid_t)pid, on != 0) == 0
               ? 0
               : OA_POSIX_EINVAL;
}

static long mono_posix_sigqueue(long pid, long sig, long value,
                                long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    process_mt_info_t info;
    if (process_mt_info((process_mt_pid_t)pid, &info) != 0 ||
        info.state == 3) {
        return OA_POSIX_ESRCH;
    }
    if (sig == 0) {
        return 0;
    }
    if (sig < 0 || sig > 64) {
        return OA_POSIX_EINVAL;
    }
    int sender = mono_posix_pid();
    if (sig == 9) {
        mono_posix_force_kill((int)pid);
        return 0;
    }
    if (signal_mt_process_deliverable((signal_mt_pid_t)pid, (int)sig)) {
        mono_posix_wake_signal_threads((int)pid, (int)sig);
    }
    int rc = signal_mt_process_send_sigqueue((signal_mt_pid_t)pid,
                                             (int)sig, sender,
                                             (long long)value);
    if (rc == 0) {
        mono_posix_try_inject_saved((int)pid, sender);
    }
    return rc;
}

static long mono_posix_tkill(long tid, long sig, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (tid <= 0) {
        return OA_POSIX_EINVAL;
    }
    if (sig < 0 || sig > 64) {
        return OA_POSIX_EINVAL;
    }
    oa_thread_info_t info;
    if (thread_info((oa_tid_t)tid, &info) != OA_THREAD_OK) {
        return OA_POSIX_ESRCH;
    }
    int pid = mono_posix_pid();
    if (pid <= 0 || info.tgid != pid) {
        return OA_POSIX_ESRCH;
    }
    if (sig == 0) {
        return 0;
    }
    if (sig == 9) {
        mono_posix_force_kill(pid);
        return 0;
    }
    if (sig == 19) {
        return process_mt_stop_with_signal((process_mt_pid_t)info.tgid,
                                           (int)sig) == 0
                   ? 0
                   : OA_POSIX_EINVAL;
    }
    if (sig == 18) {
        (void)process_mt_continue((process_mt_pid_t)info.tgid);
    }
    if (!signal_mt_thread_is_blocked((signal_mt_tid_t)tid,
                                             (int)sig)) {
        (void)futex_interrupt_tid((int)tid);
    }
    int rc = signal_mt_thread_send_info((signal_mt_tid_t)tid,
                                                (int)sig, pid, 0, 0);
    if (rc == 0) {
        mono_posix_try_inject_saved(pid, (int)process_mt_thread_current());
    }
    return rc;
}

static long mono_posix_wait_pid(long pid, long status, long options,
                                long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int code = 0;
    process_mt_pid_t child =
        process_mt_try_wait_opts((process_mt_pid_t)pid, &code,
                                 (int)options);
    if (child < 0) {
        return (long)child;
    }
    if (status) {
        int rc = mono_posix_copy_out(status, &code, sizeof(code));
        if (rc != 0) {
            return rc;
        }
    }
    return (long)child;
}

static long mono_posix_symlink(long target, long linkpath, long a2,
                               long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char tbuf[OA_POSIX_PATH_MAX];
    char lbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(tbuf, sizeof(tbuf), target);
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_copy_path(lbuf, sizeof(lbuf), linkpath);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    return pid > 0 ? vfs_symlink(pid, tbuf, lbuf) : OA_POSIX_EINVAL;
}

static long mono_posix_link(long oldpath, long newpath, long a2,
                            long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char oldbuf[OA_POSIX_PATH_MAX];
    char newbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(oldbuf, sizeof(oldbuf), oldpath);
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_copy_path(newbuf, sizeof(newbuf), newpath);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    return pid > 0 ? vfs_link(pid, oldbuf, newbuf) : OA_POSIX_EINVAL;
}

static long mono_posix_readlink(long path, long buf, long len, long a3,
                                long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char target[OA_VFS_PATH_MAX];
    unsigned long cap = (unsigned long)len;
    if (cap > sizeof(target)) {
        cap = sizeof(target);
    }
    long n = vfs_readlink(pid, kpath, target, cap);
    if (n < 0) {
        return n;
    }
    rc = mono_posix_copy_out(buf, target, (unsigned long)n);
    return rc != 0 ? rc : n;
}

static long mono_posix_lstat(long path, long out, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_vfs_stat_t st;
    rc = vfs_lstat(pid, kpath, &st);
    if (rc < 0) {
        return rc;
    }
    rc = mono_posix_copy_out(out, &st, sizeof(st));
    return rc != 0 ? rc : 0;
}

static long mono_posix_fsync(long fd, long a1, long a2, long a3,
                             long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_fsync(pid, (int)fd);
}

static long mono_posix_chmod(long path, long mode, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_chmod(pid, kpath, (unsigned int)mode);
}

static long mono_posix_fchmod(long fd, long mode, long a2, long a3,
                              long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_fchmod(pid, (int)fd, (unsigned int)mode);
}

static long mono_posix_chown(long path, long uid, long gid,
                             long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_chown(pid, kpath, (int)uid, (int)gid);
}

static long mono_posix_lchown(long path, long uid, long gid,
                              long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_lchown(pid, kpath, (int)uid, (int)gid);
}

static long mono_posix_fchown(long fd, long uid, long gid,
                              long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_fchown(pid, (int)fd, (int)uid, (int)gid);
}

static long mono_posix_dup(long fd, long a1, long a2,
                           long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_dup(pid, pid, (int)fd);
}

static long mono_posix_dup2(long oldfd, long newfd, long a2,
                            long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (oldfd < 3 || newfd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_dup2(pid, (int)oldfd, (int)newfd);
}

static void mono_posix_seed_user_elf(void) {
#if defined(__aarch64__)
    if (!oa_init_elf) {
        return;
    }
    unsigned long size = oa_init_elf_size;
    if (size == 0 || size > OA_POSIX_EXEC_ELF_MAX) {
        return;
    }
    (void)vfs_write_file("/tmp/init.elf", oa_init_elf, size);
#endif
}

int oa_subsystem_init(void) {
    return mono_posix_init();
}

int mono_posix_init(void) {
    if (runtime_init(&g_mono_posix_runtime, &g_mono_posix_caps) != OA_OK ||
        runtime_register_iface(&g_mono_posix_runtime, OA_IFACE_MEM, 1,
                               &g_mono_posix_mem_ops) != OA_OK) {
        return OA_POSIX_EINVAL;
    }
    if (vfs_init() != 0) {
        return OA_POSIX_EINVAL;
    }
    mono_posix_seed_user_elf();
    posix_mmap_init();
    (void)process_mt_set_cleanup_hook(mono_posix_cleanup_process);
    if (timer_set_handler(mono_posix_timer_tick_handler, 0) != 0) {
        return OA_POSIX_EINVAL;
    }
    if (irq_set_end_hook(mono_posix_async_signal_frame, 0) != 0) {
        return OA_POSIX_EINVAL;
    }
    if (mono_syscall_register(OA_MONO_SYS_EXECVE, mono_posix_execve) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MMAP, mono_posix_mmap) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MUNMAP, mono_posix_munmap) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MPROTECT,
                              mono_posix_mprotect) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MSYNC, mono_posix_msync) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SETPGID, mono_posix_setpgid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETPGID, mono_posix_getpgid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SETSID, mono_posix_setsid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETSID, mono_posix_getsid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_BRK, mono_posix_brk) != 0 ||
        mono_syscall_register(OA_MONO_SYS_WRITE, mono_posix_write) != 0 ||
        mono_syscall_register(OA_MONO_SYS_READ, mono_posix_read) != 0 ||
        mono_syscall_register(OA_MONO_SYS_OPEN, mono_posix_open) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CLOSE, mono_posix_close) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LSEEK, mono_posix_lseek) != 0 ||
        mono_syscall_register(OA_MONO_SYS_STAT, mono_posix_stat) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FSTAT, mono_posix_fstat) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MKDIR, mono_posix_mkdir) != 0 ||
        mono_syscall_register(OA_MONO_SYS_UNLINK, mono_posix_unlink) != 0 ||
        mono_syscall_register(OA_MONO_SYS_RMDIR, mono_posix_rmdir) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETDENTS,
                              mono_posix_getdents) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CHDIR, mono_posix_chdir) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETCWD, mono_posix_getcwd) != 0 ||
        mono_syscall_register(OA_MONO_SYS_DUP, mono_posix_dup) != 0 ||
        mono_syscall_register(OA_MONO_SYS_DUP2, mono_posix_dup2) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FTRUNCATE,
                              mono_posix_ftruncate) != 0 ||
        mono_syscall_register(OA_MONO_SYS_RENAME, mono_posix_rename) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SYMLINK, mono_posix_symlink) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LINK, mono_posix_link) != 0 ||
        mono_syscall_register(OA_MONO_SYS_READLINK, mono_posix_readlink) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LSTAT, mono_posix_lstat) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CHMOD, mono_posix_chmod) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FCHMOD, mono_posix_fchmod) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CHOWN, mono_posix_chown) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LCHOWN, mono_posix_lchown) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FCHOWN, mono_posix_fchown) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FSYNC, mono_posix_fsync) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FORK, mono_posix_fork) != 0 ||
        mono_syscall_register(OA_MONO_SYS_KILL, mono_posix_kill) != 0 ||
        mono_syscall_register(OA_MONO_SYS_WAIT_PID, mono_posix_wait_pid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SIGNAL_TAKE,
                              mono_posix_signal_take) != 0 ||
        mono_syscall_register(OA_MONO_SYS_EXEC_TAKE,
                              mono_posix_exec_take) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SIGMASK,
                              mono_posix_sigmask) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TIMER_CREATE,
                              mono_posix_timer_create) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TIMER_SETTIME,
                              mono_posix_timer_settime) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TIMER_GETTIME,
                              mono_posix_timer_gettime) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TIMER_GETOVERRUN,
                              mono_posix_timer_getoverrun) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TIMER_DELETE,
                              mono_posix_timer_delete) != 0 ||
        mono_syscall_register(OA_MONO_SYS_THREAD_INTERRUPT,
                              mono_posix_thread_interrupt) != 0 ||
        mono_syscall_register(OA_MONO_SYS_TKILL, mono_posix_tkill) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SIG_ASYNC_RETURN,
                              mono_posix_async_signal_return_syscall) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SIG_TRAMPOLINE,
                              mono_posix_sig_trampoline) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SIGQUEUE,
                              mono_posix_sigqueue) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SIGNAL_TAKE_INFO,
                              mono_posix_signal_take_info) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SET_EUID,
                              mono_posix_set_euid) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SET_PRIORITY,
                              mono_posix_set_priority) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SET_NOCLDWAIT,
                              mono_posix_set_nocldwait) != 0) {
        return OA_POSIX_EINVAL;
    }
    return 0;
}
