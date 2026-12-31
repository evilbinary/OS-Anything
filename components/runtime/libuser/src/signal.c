/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent POSIX signal state for libuser.  Handlers and
 * alternate stacks are process-wide; blocked masks, pending event queues and
 * interruption counters are per thread.  Realtime signals queue in order;
 * standard signals coalesce.  Process directed signals are pulled from the
 * kernel only for threads that do not block them, while thread directed
 * signals stay on their target thread.
 */

#include "libuser.h"

#define OA_SIG_THREAD_SLOTS 256
#define OA_SIG_EVENT_MAX 128

typedef struct {
    int installed;
    oa_sigaction_t action;
} oa_sig_entry_t;

typedef struct {
    int sig;
    int sender;
    int code;
    long long value;
} oa_sig_event_t;

typedef struct {
    int used;
    int tid;
    int busy;
    int on_altstack;
    unsigned long blocked;
    unsigned long pending;
    unsigned long wait_mask;
    volatile unsigned long interrupt_count;
    int qcount;
    oa_sig_event_t q[OA_SIG_EVENT_MAX];
} oa_sig_tstate_t;

static oa_sig_entry_t g_sig_actions[OA_SIGMAX];
static oa_sig_tstate_t g_sig_states[OA_SIG_THREAD_SLOTS];
static int g_sig_evict;
static oa_stack_t g_sig_altstack;

static int oa_sig_valid(int sig) {
    return sig > 0 && sig < OA_SIGMAX;
}

static unsigned long oa_sig_bit(int sig) {
    return 1UL << (sig - 1);
}

static int oa_sig_tid_now(void) {
    if (oa_current_tid) {
        long t = oa_current_tid();
        if (t > 0) {
            return (int)t;
        }
    }
    return 0;
}

static oa_sig_tstate_t *oa_sig_state_for(int tid, int create) {
    for (int i = 0; i < OA_SIG_THREAD_SLOTS; i++) {
        if (g_sig_states[i].used && g_sig_states[i].tid == tid) {
            return &g_sig_states[i];
        }
    }
    if (!create) {
        return 0;
    }
    for (int i = 0; i < OA_SIG_THREAD_SLOTS; i++) {
        if (!g_sig_states[i].used) {
            oa_sig_tstate_t *st = &g_sig_states[i];
            unsigned char *raw = (unsigned char *)st;
            for (unsigned long k = 0; k < sizeof(*st); k++) {
                raw[k] = 0;
            }
            st->used = 1;
            st->tid = tid;
            return st;
        }
    }
    int slot = g_sig_evict++ % OA_SIG_THREAD_SLOTS;
    oa_sig_tstate_t *st = &g_sig_states[slot];
    unsigned char *raw = (unsigned char *)st;
    for (unsigned long k = 0; k < sizeof(*st); k++) {
        raw[k] = 0;
    }
    st->used = 1;
    st->tid = tid;
    return st;
}

static oa_sig_tstate_t *oa_sig_self(void) {
    return oa_sig_state_for(oa_sig_tid_now(), 1);
}

static int oa_sig_event_add(oa_sig_tstate_t *st, int sig, int sender,
                            int code, long long value) {
    if (!oa_sig_valid(sig)) {
        return -22;
    }
    unsigned long bit = oa_sig_bit(sig);
    int realtime = sig >= 32;
    if (!realtime && (st->pending & bit) != 0) {
        return 0;
    }
    if (st->qcount >= OA_SIG_EVENT_MAX) {
        return -11;
    }
    oa_sig_event_t *e = &st->q[st->qcount++];
    e->sig = sig;
    e->sender = sender;
    e->code = code;
    e->value = value;
    st->pending |= bit;
    return 0;
}

static void oa_sig_event_pop(oa_sig_tstate_t *st, int idx,
                             oa_sig_event_t *out) {
    *out = st->q[idx];
    for (int i = idx; i + 1 < st->qcount; i++) {
        st->q[i] = st->q[i + 1];
    }
    st->qcount--;
    int sig = out->sig;
    int more = 0;
    for (int i = 0; i < st->qcount; i++) {
        if (st->q[i].sig == sig) {
            more = 1;
            break;
        }
    }
    if (!more) {
        st->pending &= ~oa_sig_bit(sig);
    }
}

static int oa_sig_event_pick(oa_sig_tstate_t *st, unsigned long mask,
                             oa_sig_event_t *out) {
    for (int sig = 1; sig < OA_SIGMAX; sig++) {
        unsigned long bit = oa_sig_bit(sig);
        if ((st->pending & bit) == 0 || (mask & bit) == 0) {
            continue;
        }
        for (int i = 0; i < st->qcount; i++) {
            if (st->q[i].sig == sig) {
                oa_sig_event_pop(st, i, out);
                return sig;
            }
        }
        st->pending &= ~bit;
    }
    return 0;
}

typedef struct {
    oa_sig_tstate_t *st;
    oa_sigaction_t *act;
    int sig;
    oa_siginfo_t *info;
    void *context;
    int use_altstack;
    int prev_on_altstack;
} oa_sig_call_t;

static void oa_sig_call_handler(void *arg) {
    oa_sig_call_t *call = (oa_sig_call_t *)arg;
    if (call->use_altstack) {
        call->st->on_altstack = 1;
    }
    if (call->act->flags & OA_SA_SIGINFO && call->act->sigaction_fn) {
        call->act->sigaction_fn(call->sig, call->info, call->context);
    } else if (call->act->handler) {
        call->act->handler(call->sig);
    }
    call->st->on_altstack = call->prev_on_altstack;
}

#if defined(__aarch64__)
extern void oa_sig_call_on_stack(void (*fn)(void *), void *arg,
                                 void *stack_top);
__asm__(
    ".text\n"
    ".global oa_sig_call_on_stack\n"
    ".type oa_sig_call_on_stack,%function\n"
    "oa_sig_call_on_stack:\n"
    "    stp x29, x30, [sp, #-16]!\n"
    "    stp x19, x20, [sp, #-16]!\n"
    "    mov x19, sp\n"
    "    mov x9, x0\n"
    "    mov x0, x1\n"
    "    mov x3, #-16\n"
    "    and x2, x2, x3\n"
    "    mov sp, x2\n"
    "    blr x9\n"
    "    mov sp, x19\n"
    "    ldp x19, x20, [sp], #16\n"
    "    ldp x29, x30, [sp], #16\n"
    "    ret\n"
    ".size oa_sig_call_on_stack, .-oa_sig_call_on_stack\n"
);
#endif

static int oa_sig_deliver_one(oa_sig_tstate_t *st, int sig, int sender,
                              int code, long long value) {
    unsigned long bit = oa_sig_bit(sig);
    if (st->blocked & bit) {
        (void)oa_sig_event_add(st, sig, sender, code, value);
        return 0;
    }
    oa_sigaction_t act;
    if (g_sig_actions[sig].installed) {
        act = g_sig_actions[sig].action;
    } else {
        act.handler = (oa_sighandler_t)(unsigned long)OA_SIG_DFL;
        act.sigaction_fn = 0;
        act.mask = 0;
        act.flags = 0;
    }
    if (sig == 17 && (code == 5 || code == 6) &&
        g_sig_actions[17].installed &&
        (g_sig_actions[17].action.flags & OA_SA_NOCLDSTOP)) {
        return 0;
    }
    if (act.handler == (oa_sighandler_t)(unsigned long)OA_SIG_IGN &&
        !(act.flags & OA_SA_SIGINFO)) {
        return 0;
    }
    if (act.handler == (oa_sighandler_t)(unsigned long)OA_SIG_DFL &&
        !(act.flags & OA_SA_SIGINFO)) {
        switch (sig) {
        case 17: /* SIGCHLD */
        case 18: /* SIGCONT */
        case 23: /* SIGURG */
        case 28: /* SIGWINCH */
            return 0;
        default:
            (void)oa_exit_group(-sig);
            return 0;
        }
    }
    unsigned long saved_blocked = st->blocked;
    if (!(act.flags & OA_SA_NODEFER)) {
        st->blocked |= bit;
    }
    st->blocked |= act.mask;
    if (act.flags & OA_SA_RESETHAND) {
        g_sig_actions[sig].installed = 0;
    }
    oa_siginfo_t info;
    unsigned char *raw = (unsigned char *)&info;
    for (unsigned long i = 0; i < sizeof(info); i++) {
        raw[i] = 0;
    }
    info.signo = sig;
    info.code = code;
    info.pid = sender > 0 ? sender : (int)oa_getpid();
    info.uid = 0;
    info.value.val_ptr = (void *)(unsigned long)value;
    unsigned char context[16];
    for (unsigned long i = 0; i < sizeof(context); i++) {
        context[i] = 0;
    }
    int use_alt = (act.flags & OA_SA_ONSTACK) && g_sig_altstack.ss_sp &&
                  g_sig_altstack.ss_size && !st->on_altstack;
    oa_sig_call_t call;
    call.st = st;
    call.act = &act;
    call.sig = sig;
    call.info = &info;
    call.context = context;
    call.use_altstack = use_alt;
    call.prev_on_altstack = st->on_altstack;
    int saved_busy = st->busy;
    st->busy = 0;
    if (use_alt) {
        void *top = (void *)((unsigned long)g_sig_altstack.ss_sp +
                             g_sig_altstack.ss_size);
#if defined(__aarch64__)
        oa_sig_call_on_stack(oa_sig_call_handler, &call, top);
#else
        (void)top;
        oa_sig_call_handler(&call);
#endif
    } else {
        oa_sig_call_handler(&call);
    }
    st->busy = saved_busy;
    st->blocked = saved_blocked;
    __atomic_fetch_add(&st->interrupt_count, 1, __ATOMIC_RELEASE);
    return 1;
}

static int oa_sig_drain_pending(oa_sig_tstate_t *st) {
    int delivered = 0;
    for (;;) {
        unsigned long allowed = ~(st->blocked | st->wait_mask);
        oa_sig_event_t ev;
        int sig = oa_sig_event_pick(st, allowed, &ev);
        if (sig <= 0) {
            return delivered;
        }
        delivered += oa_sig_deliver_one(st, sig, ev.sender, ev.code,
                                        ev.value);
    }
}

long oa_sigaction(int sig, const oa_sigaction_t *act, oa_sigaction_t *old) {
    if (!oa_sig_valid(sig) || sig == 9 || sig == 19) {
        return -22;
    }
    if (old) {
        if (g_sig_actions[sig].installed) {
            *old = g_sig_actions[sig].action;
        } else {
            oa_sigaction_t dfl;
            dfl.handler = (oa_sighandler_t)(unsigned long)OA_SIG_DFL;
            dfl.sigaction_fn = 0;
            dfl.mask = 0;
            dfl.flags = 0;
            *old = dfl;
        }
    }
    if (act) {
        g_sig_actions[sig].action = *act;
        g_sig_actions[sig].installed = 1;
        if (sig == 17 && oa_nocldwait_sync) {
            oa_nocldwait_sync((act->flags & OA_SA_NOCLDWAIT) != 0);
        }
    }
    return 0;
}

long oa_signal(int sig, oa_sighandler_t handler) {
    oa_sigaction_t act;
    act.handler = handler;
    act.sigaction_fn = 0;
    act.mask = 0;
    act.flags = OA_SA_RESTART;
    long rc = oa_sigaction(sig, &act, 0);
    return rc < 0 ? rc : 0;
}

long oa_sigaltstack(const oa_stack_t *ss, oa_stack_t *old) {
    oa_sig_tstate_t *st = oa_sig_self();
    if (old) {
        if (g_sig_altstack.ss_sp && g_sig_altstack.ss_size) {
            *old = g_sig_altstack;
            old->ss_flags = st->on_altstack ? OA_SS_ONSTACK : 0;
        } else {
            old->ss_sp = 0;
            old->ss_flags = OA_SS_DISABLE;
            old->ss_size = 0;
        }
    }
    if (ss) {
        if (st->on_altstack) {
            return -1;
        }
        if (ss->ss_flags & OA_SS_ONSTACK) {
            return -22;
        }
        if (ss->ss_flags & ~OA_SS_DISABLE) {
            return -22;
        }
        if (ss->ss_flags & OA_SS_DISABLE) {
            g_sig_altstack.ss_sp = 0;
            g_sig_altstack.ss_flags = OA_SS_DISABLE;
            g_sig_altstack.ss_size = 0;
            return 0;
        }
        if (!ss->ss_sp || ss->ss_size == 0) {
            return -22;
        }
        g_sig_altstack.ss_sp = ss->ss_sp;
        g_sig_altstack.ss_flags = 0;
        g_sig_altstack.ss_size = ss->ss_size;
    }
    return 0;
}

static void oa_sig_fill_info(int sig, int sender, int code, long long value,
                             oa_siginfo_t *info) {
    if (!info) {
        return;
    }
    unsigned char *raw = (unsigned char *)info;
    for (unsigned long i = 0; i < sizeof(*info); i++) {
        raw[i] = 0;
    }
    info->signo = sig;
    info->err = 0;
    info->code = code;
    info->pid = sender > 0 ? sender : (int)oa_getpid();
    info->uid = 0;
    info->value.val_ptr = (void *)(unsigned long)value;
}

static void oa_sig_fetch_remote_allowed(oa_sig_tstate_t *st,
                                        unsigned long allowed) {
    for (int i = 0; i < OA_SIGMAX; i++) {
        if (st->qcount >= OA_SIG_EVENT_MAX) {
            break;
        }
        if (oa_sig_remote_take_info) {
            oa_siginfo_t info;
            unsigned char *raw = (unsigned char *)&info;
            for (unsigned long k = 0; k < sizeof(info); k++) {
                raw[k] = 0;
            }
            long sig = oa_sig_remote_take_info(allowed, &info);
            if (sig <= 0) {
                break;
            }
            if (sig >= OA_SIGMAX) {
                continue;
            }
            (void)oa_sig_event_add(st, (int)sig, info.pid, info.code,
                                   (long long)(long)info.value.val_ptr);
        } else {
            int sender = 0;
            long sig = oa_sig_remote_take(allowed, &sender);
            if (sig <= 0) {
                break;
            }
            if (sig >= OA_SIGMAX) {
                continue;
            }
            (void)oa_sig_event_add(st, (int)sig, sender, 0, 0);
        }
    }
}

static void oa_sig_fetch_remote_raw(oa_sig_tstate_t *st) {
    oa_sig_fetch_remote_allowed(st, ~st->blocked);
}

static void oa_sig_fetch_remote(oa_sig_tstate_t *st) {
    if (st->busy) {
        return;
    }
    st->busy = 1;
    oa_sig_fetch_remote_raw(st);
    st->busy = 0;
}

unsigned long oa_sig_interrupt_count(void) {
    oa_sig_tstate_t *st = oa_sig_self();
    return __atomic_load_n(&st->interrupt_count, __ATOMIC_ACQUIRE);
}

int oa_sig_pending_for(unsigned long mask) {
    oa_sig_tstate_t *st = oa_sig_self();
    oa_sig_fetch_remote(st);
    return mask != 0 && (st->pending & mask) != 0;
}

int oa_sig_accept(unsigned long mask, oa_siginfo_t *info) {
    oa_sig_tstate_t *st = oa_sig_self();
    oa_sig_fetch_remote_allowed(st, ~st->blocked | mask);
    (void)oa_sig_drain_pending(st);
    oa_sig_event_t ev;
    int sig = oa_sig_event_pick(st, mask, &ev);
    if (sig <= 0) {
        return 0;
    }
    oa_sig_fill_info(sig, ev.sender, ev.code, ev.value, info);
    return sig;
}

long oa_sigtimedwait_mask(unsigned long mask, oa_siginfo_t *info,
                          long timeout_ms) {
    if (mask == 0 || (mask & ((1UL << 8) | (1UL << 18))) != 0) {
        return -22;
    }
    oa_sig_tstate_t *st = oa_sig_self();
    unsigned long saved_wait = st->wait_mask;
    st->wait_mask |= mask;
    unsigned long long deadline = 0;
    long result = -11;
    if (timeout_ms > 0) {
        long long now = oa_clock_ms();
        if (now < 0) {
            result = now;
            goto out;
        }
        deadline = (unsigned long long)now + (unsigned long long)timeout_ms;
    }
    for (;;) {
        int sig = oa_sig_accept(mask, info);
        if (sig > 0) {
            result = sig;
            break;
        }
        if (timeout_ms == 0) {
            result = -11;
            break;
        }
        unsigned long step = 1;
        if (timeout_ms > 0) {
            long long now = oa_clock_ms();
            if (now < 0) {
                result = now;
                break;
            }
            if ((unsigned long long)now >= deadline) {
                result = -11;
                break;
            }
            unsigned long long remain = deadline - (unsigned long long)now;
            if (remain < step) {
                step = (unsigned long)remain;
            }
            if (step == 0) {
                result = -11;
                break;
            }
        }
        long rc = oa_sleep_ms(step);
        if (rc == -4) {
            continue;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            result = rc;
            break;
        }
    }
out:
    st->wait_mask = saved_wait;
    return result;
}

long oa_sigprocmask_mask(int how, unsigned long mask, unsigned long *old) {
    if (how != OA_SIG_BLOCK && how != OA_SIG_UNBLOCK &&
        how != OA_SIG_SETMASK) {
        return -22;
    }
    oa_sig_tstate_t *st = oa_sig_self();
    if (old) {
        *old = st->blocked;
    }
    if (how == OA_SIG_BLOCK) {
        st->blocked |= mask;
    } else if (how == OA_SIG_UNBLOCK) {
        st->blocked &= ~mask;
    } else {
        st->blocked = mask;
    }
    st->blocked &= ~((1UL << 8) | (1UL << 18));
    if (oa_sig_mask_sync) {
        oa_sig_mask_sync(st->blocked);
    }
    oa_sig_fetch_remote(st);
    (void)oa_sig_drain_pending(st);
    return 0;
}

long oa_sigprocmask(int how, unsigned int mask) {
    return oa_sigprocmask_mask(how, (unsigned long)mask, 0);
}

long oa_sigpending_mask(unsigned long *pending) {
    if (!pending) {
        return -14;
    }
    oa_sig_tstate_t *st = oa_sig_self();
    oa_sig_fetch_remote_allowed(st, ~0UL);
    (void)oa_sig_drain_pending(st);
    *pending = st->pending;
    return 0;
}

long oa_raise(int sig) {
    if (!oa_sig_valid(sig)) {
        return -22;
    }
    oa_sig_tstate_t *st = oa_sig_self();
    (void)oa_sig_deliver_one(st, sig, 0, 0, 0);
    return 0;
}

long oa_sigsuspend_mask(unsigned long mask) {
    oa_sig_tstate_t *st = oa_sig_self();
    unsigned long saved = st->blocked;
    st->blocked = mask & ~((1UL << 8) | (1UL << 18));
    if (oa_sig_mask_sync) {
        oa_sig_mask_sync(st->blocked);
    }
    for (;;) {
        oa_sig_fetch_remote(st);
        if (oa_sig_drain_pending(st) > 0) {
            st->blocked = saved;
            if (oa_sig_mask_sync) {
                oa_sig_mask_sync(st->blocked);
            }
            return -4;
        }
        unsigned long seq = oa_sig_interrupt_count();
        long rc = oa_sleep_ms(1);
        if (oa_sig_interrupt_count() != seq) {
            st->blocked = saved;
            if (oa_sig_mask_sync) {
                oa_sig_mask_sync(st->blocked);
            }
            return -4;
        }
        if (rc == -4) {
            continue;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            st->blocked = saved;
            if (oa_sig_mask_sync) {
                oa_sig_mask_sync(st->blocked);
            }
            return rc;
        }
    }
}

long oa_kill(long pid, long sig) {
    if (sig < 0 || sig >= OA_SIGMAX) {
        return -22;
    }
    if (pid > 0) {
        long rc = oa_kill_remote(pid, sig);
        if (rc == -95 || rc == -38) {
            long self = oa_getpid();
            if (self > 0 && pid == self) {
                if (sig == 0) {
                    return 0;
                }
                return oa_raise((int)sig);
            }
        }
        return rc;
    }
    long rc = oa_kill_remote(pid, sig);
    if (rc == -22 && (pid == 0 || pid == -1)) {
        if (sig == 0) {
            return 0;
        }
        return oa_raise((int)sig);
    }
    return rc;
}

int oa_sig_remote_check(void) {
    oa_sig_tstate_t *st = oa_sig_self();
    if (st->busy) {
        return 0;
    }
    st->busy = 1;
    oa_sig_fetch_remote_raw(st);
    int delivered = oa_sig_drain_pending(st);
    st->busy = 0;
    return delivered;
}

void oa_sig_async_dispatch(void) {
    (void)oa_sig_remote_check();
}

void oa_sig_reset_pending(void) {
    oa_sig_tstate_t *st = oa_sig_self();
    st->pending = 0;
    st->qcount = 0;
}

int oa_sig_fork_prepare(void) {
    return oa_sig_tid_now();
}

void oa_sig_fork_child(int parent_tid) {
    oa_sig_tstate_t *parent = oa_sig_state_for(parent_tid, 0);
    unsigned long blocked = parent ? parent->blocked : 0;
    for (int i = 0; i < OA_SIG_THREAD_SLOTS; i++) {
        unsigned char *raw = (unsigned char *)&g_sig_states[i];
        for (unsigned long k = 0; k < sizeof(g_sig_states[i]); k++) {
            raw[k] = 0;
        }
    }
    oa_sig_tstate_t *st = oa_sig_self();
    st->blocked = blocked;
}
