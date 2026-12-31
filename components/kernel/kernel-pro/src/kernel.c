/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Thread-aware monolithic kernel (kernel-pro): boots the same hardware closure
 * as kernel.v1.  process-mt.v1 owns process/thread-group metadata on top of
 * thread.v1, and sched-thread.v1 selects the next TID on each timer tick.
 * The legacy process.v1 and sched.v1 paths are intentionally not used here.
 */

#include "kernel.h"
#include "process_mt.h"
#include "thread.h"
#include "futex.h"
#include "aspace.h"
#include "sched_thread.h"
#include "mono_syscall.h"
#include "serial.h"
#include "exception.h"
#include "irq.h"
#include "intc.h"
#include "cpu.h"
#include "pmm.h"
#include "mmu.h"
#include "timer.h"
#include "context.h"

__attribute__((weak)) int oa_board_init(void) {
    return 0;
}

__attribute__((weak)) int oa_app_start(void) {
    return 0;
}

/* Provided strongly by syscall-mono-posix when the profile selects it. */
__attribute__((weak)) int mono_posix_init(void) {
    return 0;
}
__attribute__((weak)) void mono_posix_timer_tick(unsigned long long ticks);
__attribute__((weak)) void mono_posix_async_signal_tick(void *frame, int tid);
__attribute__((weak)) void mono_posix_async_signal_return(void *frame);

static void halt(const char *message) {
    serial_puts("[oa] ");
    serial_puts(message);
    serial_putc('\n');
    cpu_irq_disable();
    cpu_halt();
}

#define OA_THREAD_TICK_HZ 100U
#define OA_THREAD_SCHED_MAX 256

static volatile int g_bootstrap_tick;

static volatile int g_idle_stack[2048] __attribute__((aligned(16)));
static oa_context_t g_idle_context;

static void thread_idle_entry(void *arg) {
    (void)arg;
    for (;;) {
        cpu_wfi();
    }
}

static oa_tid_t thread_pick_next(oa_tid_t current) {
    int tids[OA_THREAD_SCHED_MAX];
    int count = 0;
    int best_prio = 0;
    int have = 0;
    for (int pass = 0; pass < 2; pass++) {
        count = 0;
        for (oa_tid_t tid = thread_first();
             tid > 0 && count < OA_THREAD_SCHED_MAX;
             tid = thread_next(tid)) {
            if (!thread_is_available(tid)) {
                continue;
            }
            int prio = thread_priority(tid);
            if (pass == 0) {
                if (!have || prio > best_prio) {
                    best_prio = prio;
                    have = 1;
                }
            } else if (prio == best_prio) {
                tids[count++] = (int)tid;
            }
        }
        if (pass == 0 && !have) {
            return 0;
        }
    }
    int next = sched_thread_pick((int)cpu_id(), (int)current, tids, count);
    return next > 0 ? (oa_tid_t)next : 0;
}

static void thread_finish(void) {
    (void)thread_set_current(0);
    (void)thread_reap();
    int reaped = process_mt_reap_orphans();
    (void)thread_reap();
    serial_puts("[oa] thread sched done\n");
    if (reaped > 0) {
        serial_puts("[oa] process-mt reaped=");
        serial_putu((unsigned long long)reaped);
        serial_putc('\n');
    }
    cpu_irq_disable();
    cpu_halt();
    for (;;) {
    }
}

static int thread_any_blocked(void) {
    for (oa_tid_t tid = thread_first(); tid > 0; tid = thread_next(tid)) {
        if (thread_is_blocked(tid)) {
            return 1;
        }
    }
    return 0;
}

static void *thread_enter_idle(void) {
    if (!g_idle_context) {
        if (context_create_user(
                thread_idle_entry, 0,
                (void *)((unsigned long)g_idle_stack + sizeof(g_idle_stack)),
                (void *)g_idle_stack, sizeof(g_idle_stack), 0,
                OA_CONTEXT_FLAG_KERNEL | OA_CONTEXT_FLAG_FPU,
                &g_idle_context) != OA_CONTEXT_OK) {
            thread_finish();
        }
    }
    void *idle_frame = context_frame(g_idle_context);
    if (!idle_frame) {
        thread_finish();
    }
    context_frame_init_kernel(idle_frame, thread_idle_entry, 0);
    (void)thread_set_current(0);
    void *frame = context_activate(g_idle_context);
    if (!frame) {
        thread_finish();
    }
    return frame;
}

static void *thread_reschedule(void *frame) {
    oa_tid_t current = thread_current();
    process_mt_pid_t current_pid = process_mt_current();
    if (current_pid > 0) {
        (void)process_mt_set_frame(current_pid, frame);
    } else if (current > 0) {
        (void)thread_set_frame(current, frame);
    }
    (void)thread_reap();
    (void)process_mt_reap_orphans();

    oa_tid_t next = thread_pick_next(current);
    if (next > 0 && next != current) {
        void *next_frame = thread_switch_to(next);
        if (next_frame) {
            return next_frame;
        }
    }
    if (current > 0 && thread_is_runnable(current)) {
        return frame;
    }
    if (current <= 0 && context_current() == g_idle_context) {
        if (thread_any_blocked()) {
            return frame;
        }
        thread_finish();
        return frame;
    }
    if (thread_any_blocked()) {
        return thread_enter_idle();
    }
    thread_finish();
    return frame;
}

static void *thread_fault(void *frame) {
    oa_tid_t tid = thread_current();
    process_mt_pid_t pid = process_mt_current();
    unsigned long esr = exception_esr();
    unsigned int ec = (unsigned int)((esr >> 26) & 0x3F);
#if defined(__aarch64__)
    if (ec == 0x20 || ec == 0x21 || ec == 0x24 || ec == 0x25) {
        unsigned long far = 0;
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
        oa_aspace_t space = aspace_current();
        if (space && aspace_handle_fault(space, far) == 0) {
            return frame;
        }
    }
#endif
    unsigned long fault_pc = 0;
    context_frame_get(frame, OA_CONTEXT_REG_PC, &fault_pc);
    serial_puts("[oa] thread fault tid=");
    serial_putu((unsigned long long)(long long)tid);
    serial_puts(" pid=");
    serial_putu((unsigned long long)(long long)pid);
    serial_puts(" cause=");
    serial_puthex(exception_esr());
    serial_puts(" pc=");
    serial_puthex(fault_pc);
    serial_puts("\n");
    if (pid > 0) {
        (void)futex_remove_pid((int)pid);
        (void)process_mt_exit(pid, -11);
    } else if (tid > 0) {
        (void)futex_remove_tid((int)tid);
        (void)thread_exit(tid, -11);
    }
    return thread_reschedule(frame);
}

static void *maybe_async_signal(void *frame) {
    if (frame && mono_posix_async_signal_tick) {
        oa_tid_t tid = thread_current();
        if (tid > 0) {
            mono_posix_async_signal_tick(frame, (int)tid);
        }
    }
    return frame;
}

static void *thread_trap(void *frame) {
    unsigned int irq = intc_ack();
    if (irq < 1020) {
        irq_dispatch(irq);
        intc_eoi(irq);
        unsigned long long ticks = timer_ticks();
        (void)futex_wake_expired(ticks);
        if (mono_posix_timer_tick) {
            mono_posix_timer_tick(ticks);
        }
        if (g_bootstrap_tick) {
            g_bootstrap_tick = 0;
            process_mt_pid_t pid = process_mt_current();
            if (pid > 0) {
                return process_mt_frame(pid);
            }
            return thread_frame(thread_current());
        }
        return maybe_async_signal(thread_reschedule(frame));
    }
    return thread_fault(frame);
}

#if defined(__aarch64__)
static void *thread_svc(void *frame) {
    unsigned long nr = 0, a0 = 0, a1 = 0, a2 = 0;
    unsigned long a3 = 0, a4 = 0, a5 = 0;
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_NR, &nr);
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG0, &a0);
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG1, &a1);
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG2, &a2);
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG3, &a3);
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG4, &a4);
    (void)context_frame_get(frame, OA_CONTEXT_REG_SYSCALL_ARG5, &a5);
    if (nr == OA_MONO_SYS_SIG_ASYNC_RETURN) {
        if (mono_posix_async_signal_return) {
            mono_posix_async_signal_return(frame);
        }
        return frame;
    }
    unsigned long old_pc = 0;
    (void)context_frame_get(frame, OA_CONTEXT_REG_PC, &old_pc);
    long ret = mono_syscall_dispatch((unsigned int)nr,
                                     (long)a0, (long)a1, (long)a2,
                                     (long)a3, (long)a4, (long)a5);
    unsigned long new_pc = old_pc;
    (void)context_frame_get(frame, OA_CONTEXT_REG_PC, &new_pc);
    if (new_pc == old_pc) {
        (void)context_frame_set(frame, OA_CONTEXT_REG_RETURN,
                                (unsigned long)ret);
    }
    if (nr == OA_MONO_SYS_YIELD) {
        return thread_reschedule(frame);
    }
    oa_tid_t current = thread_current();
    if (current > 0 && !thread_is_runnable(current)) {
        return thread_reschedule(frame);
    }
    return frame;
}

void *sync_entry(void *frame) {
    unsigned long esr = exception_esr();
    unsigned int ec = (unsigned int)((esr >> 26) & 0x3F);
    if (ec == 0x15) {
        return thread_svc(frame);
    }
    return thread_fault(frame);
}
#endif

static int thread_runtime_init(unsigned int timer_irq) {
    int rc = process_mt_init();
    if (rc != 0) {
        return rc;
    }
    rc = futex_init();
    if (rc != 0) {
        return rc;
    }
    rc = mono_syscall_init();
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_init();
    if (rc != 0) {
        return rc;
    }
    sched_thread_reset();
    exception_set_dispatch(thread_trap);
    rc = timer_init(OA_THREAD_TICK_HZ);
    if (rc != 0) {
        return rc;
    }
    rc = timer_start();
    if (rc != 0) {
        return rc;
    }
    return timer_init_with_irq(timer_irq);
}

static void thread_start(void) __attribute__((noreturn));

static void thread_start(void) {
    oa_tid_t first = thread_pick_next(0);
    if (first <= 0) {
        halt("thread start failed");
    }
    if (thread_set_current(first) != 0) {
        halt("thread current failed");
    }
    serial_puts("[oa] thread sched start\n");
    g_bootstrap_tick = 1;
    exception_irq_enable();
    for (;;) {
        cpu_wfi();
    }
}

void kernel_main(const oa_boot_info_t *boot) {
    if (!boot || boot->ram_size == 0) {
        cpu_halt();
    }

    (void)serial_init_with_base(boot->uart_base, boot->uart_clock);
    serial_puts("[oa] kernel\n");

    if (intc_init_with_base(boot->gicd_base, boot->gicc_base) != 0) {
        halt("intc init failed");
    }
    if (exception_init() != 0) {
        halt("exception init failed");
    }
    if (irq_init() != 0) {
        halt("irq init failed");
    }
    serial_puts("[oa] irq ready\n");

    if (pmm_init_map(&boot->memmap) != 0) {
        halt("pmm init failed");
    }
    {
        extern void oa_boot_reserve_ram(void) __attribute__((weak));
        if (oa_boot_reserve_ram) {
            oa_boot_reserve_ram();
        }
    }
    serial_puts("[oa] pmm ok, free pages=");
    serial_putu(pmm_free_count());
    serial_putc('\n');

    void *probe = pmm_alloc();
    if (!probe) {
        halt("pmm alloc failed");
    }
    unsigned long probe_value = (unsigned long)0x4f41524bUL;
    *(volatile unsigned long *)probe = probe_value;
    if (*(volatile unsigned long *)probe != probe_value) {
        halt("pmm readback failed");
    }
    pmm_free(probe);
    serial_puts("[oa] pmm alloc ok\n");

    if (mmu_init(&boot->mmu_map) != 0 || mmu_enable() != 0) {
        halt("mmu init failed");
    }
    serial_puts("[oa] mmu ok\n");

    if (oa_board_init() != 0) {
        halt("board init failed");
    }

    if (thread_runtime_init(boot->timer_irq) != 0) {
        halt("thread init failed");
    }
    serial_puts("[oa] thread init ok\n");

    if (oa_app_start() != 0) {
        halt("app start failed");
    }
    thread_start();
}
