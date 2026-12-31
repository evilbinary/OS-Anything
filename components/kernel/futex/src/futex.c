/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Fixed-size futex wait queue table.  Private futexes are keyed by
 * (thread-group, user address) so copy-on-write page replacement cannot
 * invalidate a waiter key; shared futexes use the translated physical page
 * key so mappings shared across processes rendezvous.
 */

#include "futex.h"
#include "thread.h"

__attribute__((weak)) unsigned long cpu_flags_save(void);
__attribute__((weak)) void cpu_flags_restore(unsigned long flags);
__attribute__((weak)) void cpu_irq_disable(void);
__attribute__((weak)) void cpu_irq_enable(void);

static unsigned long futex_irq_save(void) {
    unsigned long flags = cpu_flags_save ? cpu_flags_save() : 0;
    if (cpu_irq_disable) {
        cpu_irq_disable();
    }
    return flags;
}

static void futex_irq_restore(unsigned long flags) {
    if (cpu_flags_restore) {
        cpu_flags_restore(flags);
    } else if (cpu_irq_enable) {
        cpu_irq_enable();
    }
}

#define OA_FUTEX_WAITERS 512

typedef struct {
    int used;
    unsigned long key;
    int key_pid;
    oa_tid_t tid;
    int pid;
    unsigned long long deadline;
    unsigned long long seq;
} futex_waiter_t;

static futex_waiter_t g_waiters[OA_FUTEX_WAITERS];
static unsigned long long g_futex_seq;

static int futex_uaddr_valid(const void *uaddr) {
    return uaddr && (((unsigned long)uaddr) & 3UL) == 0;
}

static unsigned long futex_shared_key(const void *uaddr) {
    unsigned long va = (unsigned long)uaddr;
    extern void *aspace_current(void) __attribute__((weak));
    extern unsigned long aspace_translate(void *, unsigned long)
        __attribute__((weak));
    if (aspace_current && aspace_translate) {
        void *space = aspace_current();
        if (space) {
            unsigned long pa = aspace_translate(space, va);
            if (pa != 0) {
                return pa;
            }
        }
    }
    return va;
}

static int futex_current_tgid(void) {
    oa_tid_t tid = thread_current();
    oa_thread_info_t info;
    if (tid <= 0 || thread_info(tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    return info.tgid;
}

static void futex_make_key(const void *uaddr, int priv, unsigned long *key,
                           int *key_pid, int *tgid_out) {
    int tgid = futex_current_tgid();
    if (tgid_out) {
        *tgid_out = tgid;
    }
    if (priv) {
        *key = (unsigned long)uaddr;
        *key_pid = tgid;
    } else {
        *key = futex_shared_key(uaddr);
        *key_pid = 0;
    }
}

int futex_init(void) {
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        g_waiters[i].used = 0;
        g_waiters[i].key = 0;
        g_waiters[i].key_pid = 0;
        g_waiters[i].tid = 0;
        g_waiters[i].pid = 0;
        g_waiters[i].deadline = 0;
        g_waiters[i].seq = 0;
    }
    g_futex_seq = 0;
    return OA_FUTEX_OK;
}

static int futex_wait_impl(void *uaddr, unsigned int expected,
                           unsigned long long deadline, int priv) {
    unsigned long flags = futex_irq_save();
    if (!futex_uaddr_valid(uaddr)) {
        futex_irq_restore(flags);
        return OA_FUTEX_EINVAL;
    }
    if (*(volatile unsigned int *)uaddr != expected) {
        futex_irq_restore(flags);
        return OA_FUTEX_EAGAIN;
    }
    oa_tid_t tid = thread_current();
    if (tid <= 0) {
        futex_irq_restore(flags);
        return OA_FUTEX_EINVAL;
    }
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK) {
        futex_irq_restore(flags);
        return OA_FUTEX_EINVAL;
    }
    int slot = -1;
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (!g_waiters[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        futex_irq_restore(flags);
        return OA_FUTEX_ENOMEM;
    }
    unsigned long key = 0;
    int key_pid = 0;
    futex_make_key(uaddr, priv, &key, &key_pid, 0);
    g_waiters[slot].used = 1;
    g_waiters[slot].key = key;
    g_waiters[slot].key_pid = key_pid;
    g_waiters[slot].tid = tid;
    g_waiters[slot].pid = info.tgid;
    g_waiters[slot].deadline = deadline;
    g_waiters[slot].seq = ++g_futex_seq;
    if (thread_block(tid) != OA_THREAD_OK) {
        g_waiters[slot].used = 0;
        g_waiters[slot].deadline = 0;
        futex_irq_restore(flags);
        return OA_FUTEX_EINVAL;
    }
    futex_irq_restore(flags);
    return OA_FUTEX_OK;
}

int futex_wait_priv(void *uaddr, unsigned int expected, int priv) {
    return futex_wait_impl(uaddr, expected, 0, priv);
}

int futex_wait(void *uaddr, unsigned int expected) {
    return futex_wait_priv(uaddr, expected, 0);
}

int futex_wait_until_priv(void *uaddr, unsigned int expected,
                          unsigned long long deadline_ticks, int priv) {
    if (!futex_uaddr_valid(uaddr)) {
        return OA_FUTEX_EINVAL;
    }
    if (*(volatile unsigned int *)uaddr != expected) {
        return OA_FUTEX_EAGAIN;
    }
    return futex_wait_impl(uaddr, expected, deadline_ticks, priv);
}

int futex_wait_until(void *uaddr, unsigned int expected,
                     unsigned long long deadline_ticks) {
    return futex_wait_until_priv(uaddr, expected, deadline_ticks, 0);
}

int futex_wake_priv(void *uaddr, int count, int priv) {
    if (!futex_uaddr_valid(uaddr)) {
        return OA_FUTEX_EINVAL;
    }
    if (count < 0) {
        count = 0x7fffffff;
    }
    if (count == 0) {
        return 0;
    }
    int woken = 0;
    unsigned long flags = futex_irq_save();
    unsigned long key = 0;
    int key_pid = 0;
    futex_make_key(uaddr, priv, &key, &key_pid, 0);
    for (int n = 0; n < count; n++) {
        int best = -1;
        int best_prio = 0;
        unsigned long long best_seq = 0;
        for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
            if (!g_waiters[i].used || g_waiters[i].key != key ||
                g_waiters[i].key_pid != key_pid) {
                continue;
            }
            int prio = thread_priority(g_waiters[i].tid);
            if (best < 0 || prio > best_prio ||
                (prio == best_prio && g_waiters[i].seq < best_seq)) {
                best = i;
                best_prio = prio;
                best_seq = g_waiters[i].seq;
            }
        }
        if (best < 0) {
            break;
        }
        oa_tid_t tid = g_waiters[best].tid;
        g_waiters[best].used = 0;
        g_waiters[best].deadline = 0;
        if (thread_wake(tid) == OA_THREAD_OK) {
            woken++;
        }
    }
    futex_irq_restore(flags);
    return woken;
}

int futex_wake(void *uaddr, int count) {
    return futex_wake_priv(uaddr, count, 0);
}

int futex_wake_expired(unsigned long long now_ticks) {
    int woken = 0;
    unsigned long flags = futex_irq_save();
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (!g_waiters[i].used || g_waiters[i].deadline == 0 ||
            now_ticks < g_waiters[i].deadline) {
            continue;
        }
        oa_tid_t tid = g_waiters[i].tid;
        g_waiters[i].used = 0;
        g_waiters[i].deadline = 0;
        if (thread_wake(tid) == OA_THREAD_OK) {
            woken++;
        }
    }
    futex_irq_restore(flags);
    return woken;
}

int futex_remove_tid(int tid) {
    int removed = 0;
    unsigned long flags = futex_irq_save();
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (g_waiters[i].used && g_waiters[i].tid == tid) {
            g_waiters[i].used = 0;
            g_waiters[i].deadline = 0;
            removed++;
        }
    }
    futex_irq_restore(flags);
    return removed;
}

int futex_interrupt_pid(int pid) {
    int interrupted = 0;
    unsigned long flags = futex_irq_save();
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (!g_waiters[i].used || g_waiters[i].pid != pid) {
            continue;
        }
        oa_tid_t tid = g_waiters[i].tid;
        g_waiters[i].used = 0;
        g_waiters[i].deadline = 0;
        (void)thread_set_result(tid, (unsigned long)(long)-4);
        if (thread_wake(tid) == OA_THREAD_OK) {
            interrupted++;
        }
    }
    futex_irq_restore(flags);
    return interrupted;
}

static int futex_interrupt_tid_result(int tid, long result) {
    int interrupted = 0;
    unsigned long flags = futex_irq_save();
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (!g_waiters[i].used || g_waiters[i].tid != tid) {
            continue;
        }
        g_waiters[i].used = 0;
        g_waiters[i].deadline = 0;
        (void)thread_set_result(g_waiters[i].tid,
                                (unsigned long)result);
        if (thread_wake(g_waiters[i].tid) == OA_THREAD_OK) {
            interrupted++;
        }
    }
    futex_irq_restore(flags);
    return interrupted;
}

int futex_interrupt_tid(int tid) {
    return futex_interrupt_tid_result(tid, -4);
}

int futex_cancel_tid(int tid) {
    return futex_interrupt_tid_result(tid, -125);
}

int futex_remove_pid(int pid) {
    int removed = 0;
    unsigned long flags = futex_irq_save();
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (g_waiters[i].used && g_waiters[i].pid == pid) {
            g_waiters[i].used = 0;
            g_waiters[i].deadline = 0;
            removed++;
        }
    }
    futex_irq_restore(flags);
    return removed;
}
