/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent POSIX signal state for libuser.  Signal masks and
 * handlers live with the process; self-directed delivery is synchronous,
 * while cross-process kill forwards to the backend oa_kill_remote() hook.
 */

#include "libuser.h"

typedef struct {
    int installed;
    oa_sigaction_t action;
} oa_sig_entry_t;

static oa_sig_entry_t g_sig_actions[OA_SIGMAX];
static unsigned long g_sig_pending;
static int g_sig_sender[OA_SIGMAX];
static unsigned long g_sig_blocked;
static oa_stack_t g_sig_altstack;

static int oa_sig_valid(int sig) {
    return sig > 0 && sig < OA_SIGMAX;
}

static unsigned long oa_sig_bit(int sig) {
    return 1UL << (sig - 1);
}

static int oa_sig_deliver_one(int sig, int sender);

static int g_sig_busy;

static int oa_sig_drain_pending(void) {
    int delivered = 0;
    for (;;) {
        int found = 0;
        for (int sig = 1; sig < OA_SIGMAX; sig++) {
            unsigned long bit = oa_sig_bit(sig);
            if ((g_sig_pending & bit) && !(g_sig_blocked & bit)) {
                int sender = g_sig_sender[sig];
                g_sig_pending &= ~bit;
                g_sig_sender[sig] = 0;
                delivered += oa_sig_deliver_one(sig, sender);
                found = 1;
                break;
            }
        }
        if (!found) {
            return delivered;
        }
    }
}

static int oa_sig_deliver_one(int sig, int sender) {
    unsigned long bit = oa_sig_bit(sig);
    if (g_sig_blocked & bit) {
        g_sig_pending |= bit;
        g_sig_sender[sig] = sender;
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
    unsigned long saved_blocked = g_sig_blocked;
    if (!(act.flags & OA_SA_NODEFER)) {
        g_sig_blocked |= bit;
    }
    g_sig_blocked |= act.mask;
    if (act.flags & OA_SA_RESETHAND) {
        g_sig_actions[sig].installed = 0;
    }
    if (act.flags & OA_SA_SIGINFO && act.sigaction_fn) {
        oa_siginfo_t info;
        unsigned char *raw = (unsigned char *)&info;
        for (unsigned long i = 0; i < sizeof(info); i++) {
            raw[i] = 0;
        }
        info.signo = sig;
        info.code = 0;
        info.pid = sender > 0 ? sender : (int)oa_getpid();
        info.uid = 0;
        unsigned char context[16];
        for (unsigned long i = 0; i < sizeof(context); i++) {
            context[i] = 0;
        }
        act.sigaction_fn(sig, &info, context);
    } else if (act.handler &&
               act.handler != (oa_sighandler_t)(unsigned long)OA_SIG_DFL &&
               act.handler != (oa_sighandler_t)(unsigned long)OA_SIG_IGN) {
        act.handler(sig);
    }
    g_sig_blocked = saved_blocked;
    (void)oa_sig_drain_pending();
    return 1;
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
    if (old) {
        if (g_sig_altstack.ss_sp && g_sig_altstack.ss_size) {
            *old = g_sig_altstack;
            old->ss_flags = 0;
        } else {
            old->ss_sp = 0;
            old->ss_flags = OA_SS_DISABLE;
            old->ss_size = 0;
        }
    }
    if (ss) {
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

static void oa_sig_fill_info(int sig, int sender, oa_siginfo_t *info) {
    if (!info) {
        return;
    }
    unsigned char *raw = (unsigned char *)info;
    for (unsigned long i = 0; i < sizeof(*info); i++) {
        raw[i] = 0;
    }
    info->signo = sig;
    info->err = 0;
    info->code = 0;
    info->pid = sender > 0 ? sender : (int)oa_getpid();
    info->uid = 0;
}

static void oa_sig_fetch_remote_raw(void) {
    for (int i = 0; i < OA_SIGMAX; i++) {
        int sender = 0;
        long sig = oa_sig_remote_take(~0UL, &sender);
        if (sig <= 0) {
            break;
        }
        if (sig >= OA_SIGMAX) {
            continue;
        }
        g_sig_pending |= oa_sig_bit((int)sig);
        g_sig_sender[sig] = sender;
    }
}

static void oa_sig_fetch_remote(void) {
    if (g_sig_busy) {
        return;
    }
    g_sig_busy = 1;
    oa_sig_fetch_remote_raw();
    g_sig_busy = 0;
}

int oa_sig_pending_for(unsigned long mask) {
    oa_sig_fetch_remote();
    (void)oa_sig_drain_pending();
    return mask != 0 && (g_sig_pending & mask) != 0;
}

int oa_sig_accept(unsigned long mask, oa_siginfo_t *info) {
    oa_sig_fetch_remote();
    (void)oa_sig_drain_pending();
    unsigned long bits = g_sig_pending & mask;
    if (bits == 0) {
        return 0;
    }
    for (int sig = 1; sig < OA_SIGMAX; sig++) {
        unsigned long bit = 1UL << (sig - 1);
        if ((bits & bit) != 0) {
            int sender = g_sig_sender[sig];
            g_sig_pending &= ~bit;
            g_sig_sender[sig] = 0;
            oa_sig_fill_info(sig, sender, info);
            return sig;
        }
    }
    return 0;
}

long oa_sigtimedwait_mask(unsigned long mask, oa_siginfo_t *info,
                          long timeout_ms) {
    if (mask == 0 || (mask & ((1UL << 8) | (1UL << 18))) != 0) {
        return -22;
    }
    unsigned long long deadline = 0;
    if (timeout_ms > 0) {
        long long now = oa_clock_ms();
        if (now < 0) {
            return now;
        }
        deadline = (unsigned long long)now + (unsigned long long)timeout_ms;
    }
    for (;;) {
        int sig = oa_sig_accept(mask, info);
        if (sig > 0) {
            return sig;
        }
        if (timeout_ms == 0) {
            return -11;
        }
        unsigned long step = 1;
        if (timeout_ms > 0) {
            long long now = oa_clock_ms();
            if (now < 0) {
                return now;
            }
            if ((unsigned long long)now >= deadline) {
                return -11;
            }
            unsigned long long remain = deadline - (unsigned long long)now;
            if (remain < step) {
                step = (unsigned long)remain;
            }
            if (step == 0) {
                return -11;
            }
        }
        long rc = oa_sleep_ms(step);
        if (rc == -4) {
            continue;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            return rc;
        }
    }
}

long oa_sigprocmask_mask(int how, unsigned long mask, unsigned long *old) {
    if (how != OA_SIG_BLOCK && how != OA_SIG_UNBLOCK &&
        how != OA_SIG_SETMASK) {
        return -22;
    }
    if (old) {
        *old = g_sig_blocked;
    }
    if (how == OA_SIG_BLOCK) {
        g_sig_blocked |= mask;
    } else if (how == OA_SIG_UNBLOCK) {
        g_sig_blocked &= ~mask;
    } else {
        g_sig_blocked = mask;
    }
    g_sig_blocked &= ~((1UL << 8) | (1UL << 18));
    oa_sig_fetch_remote();
    (void)oa_sig_drain_pending();
    return 0;
}

long oa_sigprocmask(int how, unsigned int mask) {
    return oa_sigprocmask_mask(how, (unsigned long)mask, 0);
}

long oa_sigpending_mask(unsigned long *pending) {
    if (!pending) {
        return -14;
    }
    oa_sig_fetch_remote();
    (void)oa_sig_drain_pending();
    *pending = g_sig_pending;
    return 0;
}

long oa_raise(int sig) {
    if (!oa_sig_valid(sig)) {
        return -22;
    }
    (void)oa_sig_deliver_one(sig, 0);
    return 0;
}

long oa_sigsuspend_mask(unsigned long mask) {
    unsigned long saved = g_sig_blocked;
    g_sig_blocked = mask & ~((1UL << 8) | (1UL << 18));
    for (;;) {
        oa_sig_fetch_remote();
        if (oa_sig_drain_pending() > 0) {
            break;
        }
        long rc = oa_sleep_ms(1);
        if (rc == -4) {
            continue;
        }
        if (rc < 0 && rc != -95 && rc != -38) {
            g_sig_blocked = saved;
            return rc;
        }
    }
    g_sig_blocked = saved;
    (void)oa_sig_drain_pending();
    return -4;
}

long oa_kill(long pid, long sig) {
    if (sig < 0 || sig >= OA_SIGMAX) {
        return -22;
    }
    if (pid > 0) {
        long self = oa_getpid();
        if (self > 0 && pid == self) {
            if (sig == 0) {
                return 0;
            }
            return oa_raise((int)sig);
        }
        return oa_kill_remote(pid, sig);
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
    if (g_sig_busy) {
        return 0;
    }
    g_sig_busy = 1;
    oa_sig_fetch_remote_raw();
    int delivered = oa_sig_drain_pending();
    g_sig_busy = 0;
    return delivered;
}

void oa_sig_reset_pending(void) {
    g_sig_pending = 0;
    for (int i = 0; i < OA_SIGMAX; i++) {
        g_sig_sender[i] = 0;
    }
}
