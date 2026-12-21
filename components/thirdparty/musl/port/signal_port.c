/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Thin musl ABI translation over libuser oa_sigaction/oa_sigprocmask_mask/
 * oa_raise/oa_kill signal primitives.
 */

#include <errno.h>
#include <signal.h>
#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include "libuser.h"

static stack_t g_altstack;

static unsigned long oa_sigset_to_mask(const sigset_t *set) {
    unsigned long mask = 0;
    if (!set) {
        return 0;
    }
    for (int sig = 1; sig < OA_SIGMAX; sig++) {
        unsigned int bit = (unsigned int)(sig - 1);
        unsigned int word = bit / (8U * sizeof(unsigned long));
        unsigned int off = bit % (8U * sizeof(unsigned long));
        if (set->__bits[word] & (1UL << off)) {
            mask |= 1UL << (sig - 1);
        }
    }
    return mask;
}

static void oa_sigset_from_mask(sigset_t *set, unsigned long mask) {
    if (!set) {
        return;
    }
    memset(set, 0, sizeof(*set));
    for (int sig = 1; sig < OA_SIGMAX; sig++) {
        if (mask & (1UL << (sig - 1))) {
            unsigned int bit = (unsigned int)(sig - 1);
            unsigned int word = bit / (8U * sizeof(unsigned long));
            unsigned int off = bit % (8U * sizeof(unsigned long));
            set->__bits[word] |= 1UL << off;
        }
    }
}

int sigemptyset(sigset_t *set) {
    if (!set) {
        return -1;
    }
    memset(set, 0, sizeof(*set));
    return 0;
}

int sigfillset(sigset_t *set) {
    if (!set) {
        return -1;
    }
    memset(set, 0xff, sizeof(*set));
    sigdelset(set, SIGKILL);
    sigdelset(set, SIGSTOP);
    return 0;
}

int sigaddset(sigset_t *set, int sig) {
    if (!set || sig < 1 || sig >= OA_SIGMAX) {
        errno = EINVAL;
        return -1;
    }
    unsigned int bit = (unsigned int)(sig - 1);
    set->__bits[bit / (8U * sizeof(unsigned long))] |=
        1UL << (bit % (8U * sizeof(unsigned long)));
    return 0;
}

int sigdelset(sigset_t *set, int sig) {
    if (!set || sig < 1 || sig >= OA_SIGMAX) {
        errno = EINVAL;
        return -1;
    }
    unsigned int bit = (unsigned int)(sig - 1);
    set->__bits[bit / (8U * sizeof(unsigned long))] &=
        ~(1UL << (bit % (8U * sizeof(unsigned long))));
    return 0;
}

int sigismember(const sigset_t *set, int sig) {
    if (!set || sig < 1 || sig >= OA_SIGMAX) {
        errno = EINVAL;
        return -1;
    }
    unsigned int bit = (unsigned int)(sig - 1);
    return (set->__bits[bit / (8U * sizeof(unsigned long))] &
            (1UL << (bit % (8U * sizeof(unsigned long))))) != 0;
}

int sigisemptyset(const sigset_t *set) {
    return set ? oa_sigset_to_mask(set) == 0 : 1;
}

int sigandset(sigset_t *dest, const sigset_t *left, const sigset_t *right) {
    if (!dest || !left || !right) {
        return -1;
    }
    oa_sigset_from_mask(dest, oa_sigset_to_mask(left) & oa_sigset_to_mask(right));
    return 0;
}

int sigorset(sigset_t *dest, const sigset_t *left, const sigset_t *right) {
    if (!dest || !left || !right) {
        return -1;
    }
    oa_sigset_from_mask(dest, oa_sigset_to_mask(left) | oa_sigset_to_mask(right));
    return 0;
}

int sigaction(int sig, const struct sigaction *restrict act,
              struct sigaction *restrict old) {
    oa_sigaction_t oa;
    oa_sigaction_t prev;
    memset(&oa, 0, sizeof(oa));
    if (act) {
        oa.mask = oa_sigset_to_mask(&act->sa_mask);
        oa.flags = act->sa_flags &
                   (SA_SIGINFO | SA_NODEFER | SA_RESETHAND | SA_RESTART);
        if (act->sa_flags & SA_SIGINFO) {
            oa.sigaction_fn =
                (void (*)(int, oa_siginfo_t *, void *))act->sa_sigaction;
        } else {
            oa.handler = act->sa_handler;
        }
    }
    long rc = oa_sigaction(sig, act ? &oa : NULL, old ? &prev : NULL);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    if (old) {
        memset(old, 0, sizeof(*old));
        old->sa_flags = prev.flags;
        oa_sigset_from_mask(&old->sa_mask, prev.mask);
        if (prev.flags & SA_SIGINFO) {
            old->sa_sigaction =
                (void (*)(int, siginfo_t *, void *))prev.sigaction_fn;
        } else {
            old->sa_handler = prev.handler ? prev.handler
                                           : SIG_DFL;
        }
    }
    return 0;
}

void (*signal(int sig, void (*handler)(int)))(int) {
    struct sigaction act;
    struct sigaction old;
    memset(&act, 0, sizeof(act));
    act.sa_handler = handler;
    sigemptyset(&act.sa_mask);
    act.sa_flags = SA_RESTART;
    if (sigaction(sig, &act, &old) != 0) {
        return SIG_ERR;
    }
    return old.sa_handler;
}

int sigprocmask(int how, const sigset_t *restrict set,
                sigset_t *restrict old) {
    unsigned long oldmask = 0;
    long rc = oa_sigprocmask_mask(how, set ? oa_sigset_to_mask(set) : 0,
                                  old ? &oldmask : NULL);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    if (old) {
        oa_sigset_from_mask(old, oldmask);
    }
    return 0;
}

int pthread_sigmask(int how, const sigset_t *restrict set,
                    sigset_t *restrict old) {
    return sigprocmask(how, set, old);
}

int sigpending(sigset_t *set) {
    if (!set) {
        errno = EFAULT;
        return -1;
    }
    unsigned long pending = 0;
    long rc = oa_sigpending_mask(&pending);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    oa_sigset_from_mask(set, pending);
    return 0;
}

int raise(int sig) {
    long rc = oa_raise(sig);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int kill(pid_t pid, int sig) {
    long rc = oa_kill((long)pid, (long)sig);
    if (rc < 0) {
        errno = (int)-rc;
        return -1;
    }
    return 0;
}

int pthread_kill(pthread_t thread, int sig) {
    (void)thread;
    return raise(sig);
}

int sigqueue(pid_t pid, int sig, union sigval value) {
    (void)value;
    return kill(pid, sig);
}

int sigsuspend(const sigset_t *mask) {
    long rc = oa_sigsuspend_mask(mask ? oa_sigset_to_mask(mask) : 0);
    if (rc < 0) {
        errno = (int)-rc;
    }
    return -1;
}

int sigaltstack(const stack_t *restrict ss, stack_t *restrict old) {
    if (old) {
        *old = g_altstack;
    }
    if (ss) {
        g_altstack = *ss;
    }
    return 0;
}

int siginterrupt(int sig, int flag) {
    (void)flag;
    if (sig < 1 || sig >= OA_SIGMAX) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int sighold(int sig) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, sig);
    return sigprocmask(SIG_BLOCK, &set, NULL);
}

int sigrelse(int sig) {
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, sig);
    return sigprocmask(SIG_UNBLOCK, &set, NULL);
}

void (*sigset(int sig, void (*handler)(int)))(int) {
    return signal(sig, handler);
}

int sigignore(int sig) {
    return (int)(long)signal(sig, SIG_IGN);
}

int sigpause(int sig) {
    sigset_t set;
    if (sigprocmask(SIG_BLOCK, NULL, &set) != 0) {
        return -1;
    }
    sigdelset(&set, sig);
    return sigsuspend(&set);
}
