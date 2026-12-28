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

long sim_syscall_enter(unsigned int nr, long a0, long a1, long a2, long a3,
                       long a4, long a5) {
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
