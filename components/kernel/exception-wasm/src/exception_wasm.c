/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly syscall/exception entry.  libuser/backend/wasm calls
 * oa_wasm_syscall_trap() directly (same wasm module, no host import); it
 * dispatches through the shared syscall table and drives the cooperative
 * nested scheduler:
 *   - wait: parent blocks, child runs nested inside the parent's syscall and
 *     unwinds on exit; parent then receives the saved RETURN value.
 *   - exit: the exiting process unwinds to its run boundary.
 *   - exec: the current process unwinds and restarts on its new image.
 *   - poweroff/idle: quit unwinds all the way to boot-wasm.
 */

#include "exception.h"
#include "syscall.h"
#include "process.h"
#include "context.h"
#include "cpu.h"
#include "posix.h"
#include "smp.h"
#include "sched.h"

extern int posix_take_exec_pending(void);

static exception_dispatch_t g_dispatch;
static int g_console_wait_pid;
static unsigned long g_child_result;
static int g_child_result_valid;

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

static void oa_wasm_run_pid(int pid) {
    (void)pid;
    for (;;) {
        oa_context_t ctx = context_current();
        if (!ctx) {
            return;
        }
        if (!context_wasm_is_user(ctx)) {
            return;
        }
        context_wasm_mark_started(ctx);
        unsigned long pc = context_wasm_pc(ctx);
        int argc = context_wasm_argc(ctx);
        char **argv = context_wasm_argv(ctx);
        char **envp = context_wasm_envp(ctx);
        int reason = oa_wasm_call_protected((void *)(unsigned long)pc, argc,
                                            argv, envp);
        if (reason == 1) {
            /* exec: frame PC/args were replaced by posix_proc_exec_elf. */
            context_wasm_prepare_exec(ctx);
            continue;
        }
        return;
    }
}

void oa_wasm_record_console_wait(void) {
    int pid = process_current();
    if (pid > 0) {
        g_console_wait_pid = pid;
    }
}

int oa_wasm_resume_console(void) {
    int pid = g_console_wait_pid;
    if (pid <= 0) {
        return 0;
    }
    g_console_wait_pid = 0;
    oa_wasm_run_pid(pid);
    return 0;
}

/* Keep a resident wasm process in the process table without exiting.  The
 * foreground parent is waiting on this child; wake it with status 0 and
 * unwind back so the shell can continue while ps still lists the desktop. */
void oa_wasm_park(void) {
    int pid = process_current();
    if (pid <= 0) {
        return;
    }
    oa_process_info_t info;
    int parent = 0;
    if (process_info((oa_pid_t)pid, &info) == 0) {
        parent = info.parent;
    }
    if (process_block((oa_pid_t)pid, 0) != 0) {
        return;
    }
    if (parent > 0) {
        (void)process_set_result((oa_pid_t)parent, 0);
        (void)process_wake((oa_pid_t)parent);
        (void)process_switch_to((oa_pid_t)parent);
        g_child_result = 0;
        g_child_result_valid = 1;
    }
    oa_wasm_unwind(0);
}

int exception_irq_enable(void) {
    cpu_irq_enable();
    smp_start_primary();

    int pids[64];
    int count = 0;
    for (oa_pid_t p = process_first(); p > 0 && count < 64;
         p = process_next(p)) {
        if (process_is_available(p)) {
            pids[count++] = (int)p;
        }
    }
    int next = sched_pick_pid(0, pids, count);
    if (next > 0 && process_set_current((oa_pid_t)next) == 0) {
        oa_wasm_run_pid(next);
    }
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

long oa_wasm_syscall_trap(unsigned int nr, long a0, long a1, long a2,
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
        context_wasm_prepare_exec(self);
        smp_unlock();
        oa_wasm_unwind(1);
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
            /* The C++ unwind runtime may issue libc syscalls after the
             * scheduler switched back to the parent; preserve the parent's
             * waiter result across that unwind. */
            unsigned long result = 0;
            context_get_reg(next, OA_CONTEXT_REG_RETURN, &result);
            g_child_result = result;
            g_child_result_valid = 1;
            oa_wasm_unwind(0);
        }
        int next_pid = process_current();
        oa_wasm_run_pid(next_pid);
        if (g_child_result_valid) {
            context_set_reg(self, OA_CONTEXT_REG_RETURN, g_child_result);
            g_child_result_valid = 0;
        }
        unsigned long value = 0;
        context_get_reg(self, OA_CONTEXT_REG_RETURN, &value);
        return (long)value;
    }
    smp_unlock();
    return ret;
}
