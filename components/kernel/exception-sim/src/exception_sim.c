/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host exception/syscall entry.  User code compiled with libuser/backend/host
 * calls sim_syscall_enter(), which plays the role of the SVC entry: it takes
 * the real SMP BKL, dispatches through the shared syscall table, records the
 * return register in the process context frame, and yields the vCPU token
 * when the reused posix paths request a context switch or process exit.
 */

#include "exception.h"
#include "syscall.h"
#include "process.h"
#include "context.h"
#include "cpu.h"
#include "posix.h"
#include "smp.h"

#include <stdint.h>

extern int posix_take_exec_pending(void);

static exception_dispatch_t g_dispatch;

int exception_init(void) {
    g_dispatch = 0;
    return 0;
}

int exception_set_dispatch(exception_dispatch_t fn) {
    g_dispatch = fn;
    return 0;
}

unsigned long exception_esr(void) {
    return 0;
}

int exception_irq_enable(void) {
    cpu_irq_enable();
    smp_start_primary();
    context_sim_boot_wait();
    return 0;
}

int exception_irq_disable(void) {
    cpu_irq_disable();
    return 0;
}

void *exception_frame_create(void (*entry)(void *),
                             void *arg,
                             void *stack,
                             unsigned long stack_size) {
    void *frame = context_frame_alloc(stack, stack_size);
    if (frame) {
        context_frame_init_kernel(frame, entry, arg);
    }
    return frame;
}

void *exception_frame_create_user(void (*entry)(void *),
                                  void *arg,
                                  void *kernel_stack,
                                  unsigned long kernel_stack_size,
                                  void *user_stack,
                                  unsigned long user_stack_size) {
    (void)user_stack_size;
    void *frame = context_frame_alloc(kernel_stack, kernel_stack_size);
    if (frame) {
        context_frame_init_user(frame, entry, arg, user_stack);
    }
    return frame;
}

void exception_resume(void *frame) {
    (void)frame;
    for (;;) {
        cpu_halt();
    }
}

void *exception_entry(void *frame) {
    if (g_dispatch) {
        return g_dispatch(frame);
    }
    return frame;
}

static long sim_syscall_enter_impl(unsigned int nr, long a0, long a1, long a2,
                                   long a3, long a4, long a5) {
    oa_context_t self = context_current();
    if (!self) {
        return syscall_dispatch(nr, a0, a1, a2, a3, a4, a5);
    }
    smp_lock();
    int pid = process_current();
    long ret = syscall_dispatch(nr, a0, a1, a2, a3, a4, a5);
    int exec_pending = posix_take_exec_pending();
    if (!exec_pending) {
        context_set_reg(self, OA_CONTEXT_REG_RETURN, (unsigned long)ret);
    }
    (void)syscall_take_switch_frame();

    if (exec_pending) {
        context_sim_prepare_exec(self);
        (void)context_sim_run_exec(self);
        /* New image returned without oa_exit; terminate it like crt0 would. */
        ret = syscall_dispatch(60, 0, 0, 0, 0, 0, 0);
        return ret;
    }

    if (nr == 6 && pid > 0) {
        oa_process_info_t self_info;
        if (process_info((oa_pid_t)pid, &self_info) == 0 &&
            self_info.state == 1) {
            int next_pid = posix_pick_next(pid);
            if (next_pid > 0 && next_pid != pid) {
                (void)process_set_current((oa_pid_t)next_pid);
            }
        }
    }

    oa_context_t next = context_current();
    if (next && next != self) {
        oa_process_info_t info;
        int exiting = 0;
        if (pid > 0) {
            if (process_info((oa_pid_t)pid, &info) != 0 || info.state == 3) {
                exiting = 1;
            }
        }
        smp_unlock();
        if (exiting) {
            context_sim_finish(self);
        }
        context_sim_handoff(self);
        unsigned long value = 0;
        context_get_reg(self, OA_CONTEXT_REG_RETURN, &value);
        return (long)value;
    }
    smp_unlock();
    return ret;
}

long sim_syscall_entry_c(void *raw_ptr) {
    sim_syscall_regs_t *raw = (sim_syscall_regs_t *)raw_ptr;
    unsigned int nr = 0;
    long args[6] = {0, 0, 0, 0, 0, 0};
#if defined(__x86_64__) || defined(_M_X64)
#if defined(_WIN32)
    nr = (unsigned int)raw->rcx;
    args[0] = (long)raw->rdx;
    args[1] = (long)raw->r8;
    args[2] = (long)raw->r9;
    const unsigned long long *sp =
        (const unsigned long long *)(uintptr_t)raw->rsp;
    args[3] = (long)sp[5];
    args[4] = (long)sp[6];
    args[5] = (long)sp[7];
#else
    nr = (unsigned int)raw->rdi;
    args[0] = (long)raw->rsi;
    args[1] = (long)raw->rdx;
    args[2] = (long)raw->rcx;
    args[3] = (long)raw->r8;
    args[4] = (long)raw->r9;
    const unsigned long long *sp =
        (const unsigned long long *)(uintptr_t)raw->rsp;
    args[5] = (long)sp[1];
#endif
#elif defined(__aarch64__) || defined(_M_ARM64)
    nr = (unsigned int)raw->x[0];
    for (int i = 0; i < 6; i++) {
        args[i] = (long)raw->x[1 + i];
    }
#else
#error "unsupported host architecture for syscall entry"
#endif
    context_sim_note_syscall(raw_ptr);
    long ret = sim_syscall_enter_impl(nr, args[0], args[1], args[2],
                                      args[3], args[4], args[5]);
    context_sim_clear_syscall();
    return ret;
}
