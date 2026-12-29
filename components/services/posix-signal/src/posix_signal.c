/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#include "posix_signal.h"
#include "posix_core.h"
#include "posix_pipe.h"
#include "process.h"
#include "context.h"
#include "aspace.h"
#include "serial.h"
#include "usercopy.h"

void *memcpy(void *dst, const void *src, unsigned long n);

#define OA_USER_CODE_LO 0x48000000UL
#define OA_USER_CODE_HI 0x48200000UL
#define OA_USER_STACK_LO 0x48200000UL
#define OA_USER_STACK_HI 0x48400000UL
#define OA_SIGNAL_FRAME_MAX_WORDS 128UL
#define OA_SIGNAL_FRAME_BYTES context_frame_size()

static void signal_reset_state(int pid) {
    if (!posix_core_pid_valid(pid)) {
        return;
    }
    P_SIG_PENDING(pid) = 0;
    P_SIG_BLOCKED(pid) = 0;
    for (int sig = 0; sig < 32; sig++) {
        P_SIG_HANDLERS(pid)[sig] = 0;
    }
}

int posix_signal_init(void) {
    posix_core_set_signal_hook(posix_signal_deliver);
    return 0;
}

void posix_signal_cleanup(int pid) {
    signal_reset_state(pid);
}

void posix_signal_reset_exec(int pid) {
    signal_reset_state(pid);
    (void)process_signal_clear((oa_pid_t)pid);
}

int posix_signal_send(int pid, int sig) {
    if (pid <= 0 || sig <= 0) {
        return -22;
    }
    return process_signal_send((oa_pid_t)pid, sig, process_current());
}

long posix_signal_take(unsigned long mask) {
    int pid = process_current();
    if (pid <= 0) {
        return 0;
    }
    int sig = 0;
    int sender = 0;
    if (process_signal_take((oa_pid_t)pid, mask, &sig, &sender) != 0 ||
        sig <= 0) {
        return 0;
    }
    return ((long)(unsigned int)sender << 8) | (long)(sig & 0xff);
}

void posix_signal_fork(int parent, int child) {
    if (!posix_core_pid_valid(parent) || !posix_core_pid_valid(child)) {
        return;
    }
    P_SIG_PENDING(child) = 0;
    P_SIG_BLOCKED(child) = P_SIG_BLOCKED(parent);
    for (int sig = 0; sig < 32; sig++) {
        P_SIG_HANDLERS(child)[sig] = P_SIG_HANDLERS(parent)[sig];
    }
}


long posix_signal_sigaction(long sig, long handler, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!posix_core_pid_valid(pid) || sig < 1 || sig >= 32) {
        return -22;
    }
    if (sig == 9 || sig == 19) {
        return -22;
    }
    if (handler != 0 && handler != 1 &&
        (handler < (long)OA_USER_CODE_LO || handler >= (long)OA_USER_CODE_HI)) {
        return -22;
    }
    P_SIG_HANDLERS(pid)[sig] = (unsigned long)handler;
    return 0;
}

long posix_signal_sigreturn(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!posix_core_pid_valid(pid)) {
        return -22;
    }
    unsigned long *frame = (unsigned long *)process_frame(pid);
    if (!frame) {
        return -22;
    }
    unsigned long frame_bytes = OA_SIGNAL_FRAME_BYTES;
    if (frame_bytes == 0 ||
        frame_bytes / sizeof(unsigned long) > OA_SIGNAL_FRAME_MAX_WORDS) {
        return -22;
    }
    unsigned long saved = 0;
    context_frame_get(frame, OA_CONTEXT_REG_SP, &saved);
    if ((saved & 0xFUL) || saved < OA_USER_STACK_LO + frame_bytes ||
        saved > OA_USER_STACK_HI) {
        posix_core_terminate(-1, "bad sigreturn");
        return 0;
    }
    unsigned long buf[OA_SIGNAL_FRAME_MAX_WORDS];
    if (copy_from_user(buf, (const void *)saved, frame_bytes) != 0) {
        posix_core_terminate(-1, "bad sigreturn");
        return 0;
    }
    unsigned long spsr = 0, elr = 0, sp = 0, retval = 0;
    context_frame_get(buf, OA_CONTEXT_REG_PSR, &spsr);
    context_frame_get(buf, OA_CONTEXT_REG_PC, &elr);
    context_frame_get(buf, OA_CONTEXT_REG_SP, &sp);
    context_frame_get(buf, OA_CONTEXT_REG_RETURN, &retval);
    if ((spsr & 0xFUL) != 0 || elr < OA_USER_CODE_LO || elr >= OA_USER_CODE_HI ||
        sp < OA_USER_STACK_LO || sp >= OA_USER_STACK_HI) {
        posix_core_terminate(-1, "bad sigreturn");
        return 0;
    }
    memcpy(frame, buf, frame_bytes);
    return (long)retval;
}

long posix_signal_sigprocmask(long how, long mask, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!posix_core_pid_valid(pid) || how < 0 || how > 2) {
        return -22;
    }
    unsigned int old = P_SIG_BLOCKED(pid);
    unsigned int value = (unsigned int)mask;
    if (how == 0) {
        P_SIG_BLOCKED(pid) |= value;
    } else if (how == 1) {
        P_SIG_BLOCKED(pid) &= ~value;
    } else {
        P_SIG_BLOCKED(pid) = value;
    }
    P_SIG_BLOCKED(pid) &= ~((1U << (9 - 1)) | (1U << (19 - 1)));
    return (long)old;
}

void posix_signal_deliver(unsigned long *frame) {
    int pid = process_current();
    if (!posix_core_pid_valid(pid) || !frame) {
        return;
    }
    unsigned long frame_bytes = OA_SIGNAL_FRAME_BYTES;
    if (frame_bytes == 0 ||
        frame_bytes / sizeof(unsigned long) > OA_SIGNAL_FRAME_MAX_WORDS) {
        return;
    }
    unsigned long psr = 0;
    if (context_frame_get(frame, OA_CONTEXT_REG_PSR, &psr) != OA_CONTEXT_OK ||
        (psr & 0xFUL) != 0) {
        return;
    }
    for (int sig = 1; sig < 32; sig++) {
        unsigned int bit = 1U << (sig - 1);
        if (!(P_SIG_PENDING(pid) & bit) || (P_SIG_BLOCKED(pid) & bit)) {
            continue;
        }
        unsigned long handler = P_SIG_HANDLERS(pid)[sig];
        P_SIG_PENDING(pid) &= ~bit;
        if (handler <= 1 || handler < OA_USER_CODE_LO || handler >= OA_USER_CODE_HI) {
            continue;
        }
        unsigned long sp = 0;
        context_frame_get(frame, OA_CONTEXT_REG_SP, &sp);
        if (sp < OA_USER_STACK_LO + frame_bytes ||
            sp > OA_USER_STACK_HI) {
            continue;
        }
        unsigned long saved = (sp - frame_bytes) & ~0xFUL;
        if (saved < OA_USER_STACK_LO ||
            saved + frame_bytes > OA_USER_STACK_HI) {
            continue;
        }
        if (copy_to_user((void *)saved, frame, frame_bytes) != 0) {
            continue;
        }
        context_frame_set(frame, OA_CONTEXT_REG_RETURN, (unsigned long)sig);
        context_frame_set(frame, OA_CONTEXT_REG_LR, OA_SIGNAL_TRAMPOLINE_VA);
        context_frame_set(frame, OA_CONTEXT_REG_PC, handler);
        context_frame_set(frame, OA_CONTEXT_REG_SP, saved);
        return;
    }
}

long posix_signal_kill(long pid, long sig, long a2, long a3, long a4,
                       long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (pid <= 0 || sig < 0 || sig > 31) {
        return -22;
    }
    oa_process_info_t info;
    if (process_info((oa_pid_t)pid, &info) != 0) {
        return -22;
    }
    if (sig == 0) {
        return 0;
    }
    int current = (int)pid == process_current();
    if (sig == 19) {
        if (current) {
            return -22;
        }
        if (process_is_runnable((oa_pid_t)pid)) {
            return process_stop((oa_pid_t)pid);
        }
        return process_is_stopped((oa_pid_t)pid) ? 0 : -22;
    }
    if (sig == 18) {
        if (current) {
            return 0;
        }
        if (process_is_stopped((oa_pid_t)pid)) {
            return process_continue((oa_pid_t)pid);
        }
        return (process_is_runnable((oa_pid_t)pid) ||
                process_is_blocked((oa_pid_t)pid))
                   ? 0
                   : -22;
    }
    if (sig == 9 && process_is_stopped((oa_pid_t)pid)) {
        (void)process_continue((oa_pid_t)pid);
    }
    int rc = posix_signal_send((int)pid, (int)sig);
    if (rc != 0) {
        return rc;
    }
    if (!current && process_is_blocked((oa_pid_t)pid)) {
        posix_pipe_cancel_wait((int)pid);
        (void)process_set_result((oa_pid_t)pid, (unsigned long)-4);
        (void)process_wake((oa_pid_t)pid);
    }
    return 0;
}