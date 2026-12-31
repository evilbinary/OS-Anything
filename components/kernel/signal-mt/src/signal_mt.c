/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * Multi-threaded process signal state.  Pending/blocked masks, sigqueue
 * entries and per-thread masks live here, independent of process lifecycle
 * bookkeeping in process-mt.  Process-mt calls the lifecycle hooks on
 * create/fork/exec/exit while syscall and runtime layers send/take signals.
 */

#include "signal_mt.h"
#include "thread.h"
#include "pmm.h"
#include "string.h"

#define OA_SIGNAL_PAGE_SIZE 4096UL
#define OA_SIGNAL_SIGQ_MAX 128

typedef struct {
    int sig;
    int sender;
    int code;
    long long value;
} signal_mt_sigq_t;

typedef struct signal_mt_process {
    signal_mt_pid_t pid;
    unsigned long blocked;
    unsigned long pending;
    int sender[OA_SIGNAL_MT_NSIG];
    int sigq_count;
    signal_mt_sigq_t sigq[OA_SIGNAL_SIGQ_MAX];
    struct signal_mt_process *next;
} signal_mt_process_t;

typedef struct signal_mt_thread {
    signal_mt_tid_t tid;
    int pid;
    unsigned long blocked;
    unsigned long pending;
    int sender[OA_SIGNAL_MT_NSIG];
    int code[OA_SIGNAL_MT_NSIG];
    long long value[OA_SIGNAL_MT_NSIG];
    struct signal_mt_thread *next;
} signal_mt_thread_t;

static signal_mt_process_t *g_process_head;
static signal_mt_process_t *g_process_free;
static signal_mt_thread_t *g_thread_head;
static signal_mt_thread_t *g_thread_free;

static void *alloc_page(void) {
    void *page = pmm_alloc();
    if (page) {
        memset(page, 0, OA_SIGNAL_PAGE_SIZE);
    }
    return page;
}

static int signal_max(void) {
    int max = (int)(sizeof(unsigned long) * 8);
    return max > OA_SIGNAL_MT_NSIG ? OA_SIGNAL_MT_NSIG : max;
}

static signal_mt_pid_t current_pid(void) {
    oa_tid_t tid = thread_current();
    if (tid <= 0) {
        return 0;
    }
    oa_thread_info_t info;
    if (thread_info(tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    return (signal_mt_pid_t)info.tgid;
}

static signal_mt_process_t *process_lookup(signal_mt_pid_t pid) {
    if (pid <= 0) {
        return 0;
    }
    for (signal_mt_process_t *p = g_process_head; p; p = p->next) {
        if (p->pid == pid) {
            return p;
        }
    }
    return 0;
}

static signal_mt_thread_t *thread_lookup(signal_mt_tid_t tid, int create) {
    if (tid <= 0) {
        return 0;
    }
    oa_thread_info_t info;
    if (thread_info((oa_tid_t)tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    for (signal_mt_thread_t *t = g_thread_head; t; t = t->next) {
        if (t->tid == tid && t->pid == info.tgid) {
            return t;
        }
    }
    if (!create) {
        return 0;
    }
    signal_mt_thread_t *t = g_thread_free;
    if (t) {
        g_thread_free = t->next;
        memset(t, 0, OA_SIGNAL_PAGE_SIZE);
    } else {
        t = (signal_mt_thread_t *)alloc_page();
    }
    if (!t) {
        return 0;
    }
    t->tid = tid;
    t->pid = info.tgid;
    t->next = g_thread_head;
    g_thread_head = t;
    return t;
}

static void thread_unlink_free(signal_mt_thread_t *t) {
    signal_mt_thread_t **link = &g_thread_head;
    while (*link && *link != t) {
        link = &(*link)->next;
    }
    if (*link != t) {
        return;
    }
    *link = t->next;
    t->next = g_thread_free;
    g_thread_free = t;
}

static void process_unlink_free(signal_mt_process_t *p) {
    signal_mt_process_t **link = &g_process_head;
    while (*link && *link != p) {
        link = &(*link)->next;
    }
    if (*link != p) {
        return;
    }
    *link = p->next;
    p->next = g_process_free;
    g_process_free = p;
}

int signal_mt_init(void) {
    g_process_head = 0;
    g_process_free = 0;
    g_thread_head = 0;
    g_thread_free = 0;
    return OA_SIGNAL_MT_OK;
}

static signal_mt_process_t *alloc_process_entry(signal_mt_pid_t pid) {
    signal_mt_process_t *p = g_process_free;
    if (p) {
        g_process_free = p->next;
        memset(p, 0, OA_SIGNAL_PAGE_SIZE);
    } else {
        p = (signal_mt_process_t *)alloc_page();
    }
    if (!p) {
        return 0;
    }
    p->pid = pid;
    p->next = g_process_head;
    g_process_head = p;
    return p;
}

int signal_mt_process_create(signal_mt_pid_t pid) {
    if (pid <= 0) {
        return OA_SIGNAL_MT_EINVAL;
    }
    if (process_lookup(pid)) {
        return OA_SIGNAL_MT_OK;
    }
    return alloc_process_entry(pid) ? OA_SIGNAL_MT_OK : OA_SIGNAL_MT_ENOMEM;
}

int signal_mt_process_fork(signal_mt_pid_t parent_pid,
                           signal_mt_pid_t child_pid) {
    if (child_pid <= 0) {
        return OA_SIGNAL_MT_EINVAL;
    }
    if (process_lookup(child_pid)) {
        return OA_SIGNAL_MT_OK;
    }
    signal_mt_process_t *parent = process_lookup(parent_pid);
    signal_mt_process_t *p = alloc_process_entry(child_pid);
    if (!p) {
        return OA_SIGNAL_MT_ENOMEM;
    }
    p->blocked = parent ? parent->blocked : 0;
    return OA_SIGNAL_MT_OK;
}

int signal_mt_process_remove(signal_mt_pid_t pid) {
    if (pid <= 0) {
        return OA_SIGNAL_MT_EINVAL;
    }
    signal_mt_process_t *p = process_lookup(pid);
    if (p) {
        process_unlink_free(p);
    }
    signal_mt_thread_t *t = g_thread_head;
    while (t) {
        signal_mt_thread_t *next = t->next;
        if (t->pid == pid) {
            thread_unlink_free(t);
        }
        t = next;
    }
    return p ? OA_SIGNAL_MT_OK : OA_SIGNAL_MT_ESRCH;
}

int signal_mt_process_clear(signal_mt_pid_t pid) {
    signal_mt_process_t *p = process_lookup(pid);
    if (!p) {
        return OA_SIGNAL_MT_EINVAL;
    }
    p->pending = 0;
    p->sigq_count = 0;
    for (int i = 0; i < OA_SIGNAL_MT_NSIG; i++) {
        p->sender[i] = 0;
    }
    return OA_SIGNAL_MT_OK;
}

int signal_mt_thread_set_blocked(signal_mt_tid_t tid, unsigned long mask) {
    signal_mt_thread_t *t = thread_lookup(tid, 1);
    if (!t) {
        return OA_SIGNAL_MT_ESRCH;
    }
    t->blocked = mask;
    return OA_SIGNAL_MT_OK;
}

int signal_mt_thread_is_blocked(signal_mt_tid_t tid, int sig) {
    if (sig <= 0 || sig > signal_max()) {
        return 0;
    }
    signal_mt_thread_t *t = thread_lookup(tid, 0);
    if (!t) {
        return 0;
    }
    return (t->blocked & (1UL << (sig - 1))) != 0;
}

int signal_mt_thread_send_info(signal_mt_tid_t tid, int sig, int sender,
                               int code, long long value) {
    if (sig <= 0 || sig > signal_max()) {
        return OA_SIGNAL_MT_EINVAL;
    }
    signal_mt_thread_t *t = thread_lookup(tid, 1);
    if (!t) {
        return OA_SIGNAL_MT_ESRCH;
    }
    t->sender[sig - 1] = sender;
    t->code[sig - 1] = code;
    t->value[sig - 1] = value;
    t->pending |= 1UL << (sig - 1);
    return OA_SIGNAL_MT_OK;
}

int signal_mt_thread_send(signal_mt_tid_t tid, int sig, int sender) {
    return signal_mt_thread_send_info(tid, sig, sender, 0, 0);
}

int signal_mt_thread_take_info_mask(signal_mt_tid_t tid, unsigned long mask,
                                    int *sig, int *sender, int *code,
                                    long long *value) {
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    if (code) {
        *code = 0;
    }
    if (value) {
        *value = 0;
    }
    signal_mt_thread_t *t = thread_lookup(tid, 0);
    if (!t) {
        return OA_SIGNAL_MT_OK;
    }
    int max = signal_max();
    for (int i = 0; i < max; i++) {
        unsigned long bit = 1UL << i;
        if ((t->pending & bit) == 0 || (mask & bit) == 0) {
            continue;
        }
        t->pending &= ~bit;
        if (sig) {
            *sig = i + 1;
        }
        if (sender) {
            *sender = t->sender[i];
        }
        if (code) {
            *code = t->code[i];
        }
        if (value) {
            *value = t->value[i];
        }
        t->sender[i] = 0;
        t->code[i] = 0;
        t->value[i] = 0;
        return OA_SIGNAL_MT_OK;
    }
    return OA_SIGNAL_MT_OK;
}

int signal_mt_thread_take_info(signal_mt_tid_t tid, int *sig, int *sender,
                               int *code, long long *value) {
    return signal_mt_thread_take_info_mask(tid, ~0UL, sig, sender, code,
                                           value);
}

int signal_mt_thread_take(signal_mt_tid_t tid, int *sig, int *sender) {
    return signal_mt_thread_take_info(tid, sig, sender, 0, 0);
}

int signal_mt_thread_take_mask(signal_mt_tid_t tid, unsigned long mask,
                               int *sig, int *sender) {
    return signal_mt_thread_take_info_mask(tid, mask, sig, sender, 0, 0);
}

int signal_mt_thread_clear(signal_mt_tid_t tid) {
    signal_mt_thread_t *t = g_thread_head;
    while (t) {
        signal_mt_thread_t *next = t->next;
        if (t->tid == tid) {
            thread_unlink_free(t);
        }
        t = next;
    }
    return OA_SIGNAL_MT_OK;
}

int signal_mt_thread_deliverable(signal_mt_tid_t tid) {
    oa_thread_info_t info;
    if (thread_info((oa_tid_t)tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    signal_mt_process_t *p = process_lookup((signal_mt_pid_t)info.tgid);
    if (!p) {
        return 0;
    }
    signal_mt_thread_t *t = thread_lookup(tid, 0);
    unsigned long blocked = t ? t->blocked : 0;
    if (t && (t->pending & ~blocked) != 0) {
        return 1;
    }
    return (p->pending & ~blocked) != 0;
}

static void reset_thread_entry(signal_mt_thread_t *t,
                               unsigned long blocked) {
    t->blocked = blocked;
    t->pending = 0;
    for (int i = 0; i < OA_SIGNAL_MT_NSIG; i++) {
        t->sender[i] = 0;
        t->code[i] = 0;
        t->value[i] = 0;
    }
}

int signal_mt_thread_copy(signal_mt_tid_t from_tid, signal_mt_tid_t to_tid) {
    if (to_tid <= 0) {
        return OA_SIGNAL_MT_ESRCH;
    }
    oa_thread_info_t info;
    if (thread_info((oa_tid_t)to_tid, &info) != OA_THREAD_OK) {
        return OA_SIGNAL_MT_ESRCH;
    }
    signal_mt_thread_t *src = thread_lookup(from_tid, 0);
    signal_mt_thread_t *dst = thread_lookup(to_tid, 0);
    if (!src) {
        if (dst) {
            reset_thread_entry(dst, 0);
        }
        return OA_SIGNAL_MT_OK;
    }
    if (!dst) {
        dst = thread_lookup(to_tid, 1);
    }
    if (!dst) {
        return OA_SIGNAL_MT_ESRCH;
    }
    reset_thread_entry(dst, src->blocked);
    return OA_SIGNAL_MT_OK;
}

int signal_mt_process_deliverable(signal_mt_pid_t pid, int sig) {
    if (sig <= 0 || sig > signal_max()) {
        return 0;
    }
    signal_mt_process_t *p = process_lookup(pid);
    if (!p) {
        return 0;
    }
    int found_thread = 0;
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) != OA_THREAD_OK || info.tgid != pid ||
            info.state == OA_THREAD_STATE_EXITED) {
            continue;
        }
        found_thread = 1;
        if (!signal_mt_thread_is_blocked((signal_mt_tid_t)tid, sig)) {
            return 1;
        }
    }
    if (!found_thread) {
        return (p->blocked & (1UL << (sig - 1))) == 0;
    }
    return 0;
}

static int process_enqueue(signal_mt_pid_t pid, int sig, int sender, int code,
                           long long value) {
    if (sig <= 0 || sig > signal_max()) {
        return OA_SIGNAL_MT_EINVAL;
    }
    signal_mt_process_t *p = process_lookup(pid);
    if (!p) {
        return OA_SIGNAL_MT_ESRCH;
    }
    unsigned long bit = 1UL << (sig - 1);
    int realtime = sig >= 32;
    if (!realtime && (p->pending & bit) != 0) {
        p->sender[sig - 1] = sender;
    } else {
        if (p->sigq_count >= OA_SIGNAL_SIGQ_MAX) {
            return OA_SIGNAL_MT_EAGAIN;
        }
        signal_mt_sigq_t *e = &p->sigq[p->sigq_count++];
        e->sig = sig;
        e->sender = sender;
        e->code = code;
        e->value = value;
        p->sender[sig - 1] = sender;
    }
    p->pending |= bit;
    if (!signal_mt_process_deliverable(pid, sig)) {
        return OA_SIGNAL_MT_OK;
    }
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        oa_thread_info_t info;
        if (thread_info(tid, &info) == OA_THREAD_OK && info.tgid == pid &&
            info.state == OA_THREAD_STATE_BLOCKED &&
            !signal_mt_thread_is_blocked((signal_mt_tid_t)tid, sig)) {
            (void)thread_wake(tid);
        }
    }
    return OA_SIGNAL_MT_OK;
}

int signal_mt_process_send_info(signal_mt_pid_t pid, int sig, int sender,
                                int code, long long value) {
    return process_enqueue(pid, sig, sender, code, value);
}

int signal_mt_process_send(signal_mt_pid_t pid, int sig, int sender) {
    return process_enqueue(pid, sig, sender, 0, 0);
}

int signal_mt_process_send_sigqueue(signal_mt_pid_t pid, int sig, int sender,
                                    long long value) {
    return process_enqueue(pid, sig, sender, -1, value);
}

int signal_mt_process_set_blocked(signal_mt_pid_t pid, unsigned long mask) {
    if (pid == 0) {
        pid = current_pid();
    }
    signal_mt_process_t *p = process_lookup(pid);
    if (!p) {
        return OA_SIGNAL_MT_ESRCH;
    }
    p->blocked = mask;
    oa_tid_t tid = thread_current();
    if (tid > 0) {
        (void)signal_mt_thread_set_blocked((signal_mt_tid_t)tid, mask);
    }
    return OA_SIGNAL_MT_OK;
}

int signal_mt_process_is_blocked(signal_mt_pid_t pid, int sig) {
    if (pid == 0) {
        pid = current_pid();
    }
    if (sig <= 0 || sig > signal_max()) {
        return 0;
    }
    return !signal_mt_process_deliverable(pid, sig);
}

int signal_mt_process_take(signal_mt_pid_t pid, unsigned long mask, int *sig,
                           int *sender) {
    signal_mt_process_t *p = process_lookup(pid);
    if (!p) {
        return OA_SIGNAL_MT_ESRCH;
    }
    int max = signal_max();
    for (int i = 0; i < max; i++) {
        unsigned long bit = 1UL << i;
        if ((p->pending & mask & bit) == 0) {
            continue;
        }
        p->pending &= ~bit;
        if (sig) {
            *sig = i + 1;
        }
        if (sender) {
            *sender = p->sender[i];
        }
        p->sender[i] = 0;
        return OA_SIGNAL_MT_OK;
    }
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    return OA_SIGNAL_MT_OK;
}

int signal_mt_process_take_info(signal_mt_pid_t pid, unsigned long mask,
                                int *sig, int *sender, int *code,
                                long long *value) {
    if (sig) {
        *sig = 0;
    }
    if (sender) {
        *sender = 0;
    }
    if (code) {
        *code = 0;
    }
    if (value) {
        *value = 0;
    }
    signal_mt_process_t *p = process_lookup(pid);
    if (!p) {
        return OA_SIGNAL_MT_ESRCH;
    }
    int max = signal_max();
    int chosen = 0;
    for (int s = 1; s <= max; s++) {
        unsigned long bit = 1UL << (s - 1);
        if ((p->pending & bit) == 0 || (mask & bit) == 0) {
            continue;
        }
        int found = 0;
        for (int i = 0; i < p->sigq_count; i++) {
            if (p->sigq[i].sig == s) {
                found = 1;
                break;
            }
        }
        if (found) {
            chosen = s;
            break;
        }
        if (chosen == 0) {
            chosen = -s;
        }
    }
    if (chosen == 0) {
        return OA_SIGNAL_MT_OK;
    }
    if (chosen < 0) {
        int s = -chosen;
        unsigned long bit = 1UL << (s - 1);
        p->pending &= ~bit;
        if (sig) {
            *sig = s;
        }
        if (sender) {
            *sender = p->sender[s - 1];
        }
        p->sender[s - 1] = 0;
        return OA_SIGNAL_MT_OK;
    }
    int s = chosen;
    int idx = -1;
    for (int i = 0; i < p->sigq_count; i++) {
        if (p->sigq[i].sig == s) {
            idx = i;
            break;
        }
    }
    if (idx >= 0) {
        signal_mt_sigq_t *e = &p->sigq[idx];
        if (sig) {
            *sig = e->sig;
        }
        if (sender) {
            *sender = e->sender;
        }
        if (code) {
            *code = e->code;
        }
        if (value) {
            *value = e->value;
        }
        for (int i = idx; i + 1 < p->sigq_count; i++) {
            p->sigq[i] = p->sigq[i + 1];
        }
        p->sigq_count--;
    }
    int more = 0;
    for (int i = 0; i < p->sigq_count; i++) {
        if (p->sigq[i].sig == s) {
            more = 1;
            break;
        }
    }
    if (!more) {
        p->pending &= ~(1UL << (s - 1));
        p->sender[s - 1] = 0;
    }
    return OA_SIGNAL_MT_OK;
}
