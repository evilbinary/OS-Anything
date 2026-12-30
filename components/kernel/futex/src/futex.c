/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Fixed-size futex wait queue table keyed by aligned user address.  Blocking
 * and wakeup reuse thread.v1; syscall layers own user memory access checks.
 */

#include "futex.h"
#include "thread.h"

#define OA_FUTEX_WAITERS 64

typedef struct {
    int used;
    void *uaddr;
    oa_tid_t tid;
    int pid;
    unsigned long long deadline;
} futex_waiter_t;

static futex_waiter_t g_waiters[OA_FUTEX_WAITERS];

static int futex_uaddr_valid(const void *uaddr) {
    return uaddr && (((unsigned long)uaddr) & 3UL) == 0;
}

int futex_init(void) {
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        g_waiters[i].used = 0;
        g_waiters[i].uaddr = 0;
        g_waiters[i].tid = 0;
        g_waiters[i].pid = 0;
        g_waiters[i].deadline = 0;
    }
    return OA_FUTEX_OK;
}

static int futex_wait_impl(void *uaddr, unsigned int expected,
                           unsigned long long deadline) {
    if (!futex_uaddr_valid(uaddr)) {
        return OA_FUTEX_EINVAL;
    }
    if (*(volatile unsigned int *)uaddr != expected) {
        return OA_FUTEX_EAGAIN;
    }
    oa_tid_t tid = thread_current();
    if (tid <= 0) {
        return OA_FUTEX_EINVAL;
    }
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK) {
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
        return OA_FUTEX_ENOMEM;
    }
    g_waiters[slot].used = 1;
    g_waiters[slot].uaddr = uaddr;
    g_waiters[slot].tid = tid;
    g_waiters[slot].pid = info.tgid;
    g_waiters[slot].deadline = deadline;
    if (thread_block(tid) != OA_THREAD_OK) {
        g_waiters[slot].used = 0;
        g_waiters[slot].deadline = 0;
        return OA_FUTEX_EINVAL;
    }
    return OA_FUTEX_OK;
}

int futex_wait(void *uaddr, unsigned int expected) {
    return futex_wait_impl(uaddr, expected, 0);
}

int futex_wait_until(void *uaddr, unsigned int expected,
                     unsigned long long deadline_ticks) {
    if (!futex_uaddr_valid(uaddr)) {
        return OA_FUTEX_EINVAL;
    }
    if (*(volatile unsigned int *)uaddr != expected) {
        return OA_FUTEX_EAGAIN;
    }
    return futex_wait_impl(uaddr, expected, deadline_ticks);
}

int futex_wake(void *uaddr, int count) {
    if (!futex_uaddr_valid(uaddr)) {
        return OA_FUTEX_EINVAL;
    }
    if (count <= 0) {
        return 0;
    }
    int woken = 0;
    for (int i = 0; i < OA_FUTEX_WAITERS && woken < count; i++) {
        if (!g_waiters[i].used || g_waiters[i].uaddr != uaddr) {
            continue;
        }
        oa_tid_t tid = g_waiters[i].tid;
        g_waiters[i].used = 0;
        g_waiters[i].deadline = 0;
        if (thread_wake(tid) == OA_THREAD_OK) {
            woken++;
        }
    }
    return woken;
}

int futex_wake_expired(unsigned long long now_ticks) {
    int woken = 0;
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
    return woken;
}

int futex_remove_tid(int tid) {
    int removed = 0;
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (g_waiters[i].used && g_waiters[i].tid == tid) {
            g_waiters[i].used = 0;
            g_waiters[i].deadline = 0;
            removed++;
        }
    }
    return removed;
}

int futex_interrupt_pid(int pid) {
    int interrupted = 0;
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
    return interrupted;
}

int futex_remove_pid(int pid) {
    int removed = 0;
    for (int i = 0; i < OA_FUTEX_WAITERS; i++) {
        if (g_waiters[i].used && g_waiters[i].pid == pid) {
            g_waiters[i].used = 0;
            g_waiters[i].deadline = 0;
            removed++;
        }
    }
    return removed;
}
