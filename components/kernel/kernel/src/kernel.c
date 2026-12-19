/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Standard baremetal kernel assembled from the existing component services:
 * common boot init plus the process/scheduler runtime.  Simple boot
 * self-tests live in kernel-mini.
 */

#include "kernel.h"
#include "serial.h"
#include "exception.h"
#include "irq.h"
#include "intc.h"
#include "cpu.h"
#include "pmm.h"
#include "mmu.h"
#include "timer.h"
#include "context.h"
#include "process.h"
#include "sched.h"

__attribute__((weak)) int oa_board_init(void) {
    return 0;
}

__attribute__((weak)) int oa_app_start(void) {
    return 0;
}

static void halt(const char *message) {
    serial_puts("[oa] ");
    serial_puts(message);
    serial_putc('\n');
    cpu_halt();
}

#define OA_PROCESS_TICK_HZ 100U
#define OA_PROCESS_SCHED_PIDS 8

static volatile int g_proc_boot_stub;

static int proc_pick_next_pid(void) {
    int pids[OA_PROCESS_SCHED_PIDS];
    int count = 0;
    for (oa_pid_t pid = process_first();
         pid > 0 && count < OA_PROCESS_SCHED_PIDS;
         pid = process_next(pid)) {
        if (process_is_available(pid)) {
            pids[count++] = (int)pid;
        }
    }
    int next = sched_pick_pid((int)cpu_id(), pids, count);
    return next > 0 ? next : 0;
}

static void *proc_reschedule(void *frame) {
    int current = process_current();
    if (current > 0) {
        process_set_frame(current, frame);
    }
    int next = proc_pick_next_pid();
    if (next <= 0) {
        cpu_halt();
    }
    if (next != current) {
        void *next_frame = process_switch_to(next);
        if (next_frame) {
            return next_frame;
        }
    }
    if (current > 0 && process_is_runnable(current)) {
        return frame;
    }
    cpu_halt();
    return frame;
}

static void *proc_trap(void *frame) {
    unsigned int irq = intc_ack();
    if (irq < 1020) {
        irq_dispatch(irq);
        intc_eoi(irq);
        if (g_proc_boot_stub) {
            g_proc_boot_stub = 0;
            return process_frame(process_current());
        }
        return proc_reschedule(frame);
    }

    int pid = process_current();
    g_proc_boot_stub = 0;
    unsigned long fault_pc = 0;
    context_frame_get(frame, OA_CONTEXT_REG_PC, &fault_pc);
    serial_puts("[oa] proc fault pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" cause=");
    serial_puthex(exception_esr());
    serial_puts(" pc=");
    serial_puthex(fault_pc);
    serial_puts("\n");
    if (pid > 0) {
        process_exit(pid, -1);
    }
    return proc_reschedule(frame);
}

static void proc_on_tick(void *arg) {
    (void)arg;
    process_account_tick();
    process_wake_expired(timer_ticks());
}

int oa_process_spawn(const char *name, void (*entry)(void *), void *arg,
                     void *stack, unsigned long stack_size) {
    if (!entry || !stack || stack_size < 4096UL) {
        return -22;
    }
    unsigned long top = ((unsigned long)stack + stack_size) & ~15UL;
    oa_pid_t pid = process_create(entry, arg, (void *)top, stack, stack_size);
    if (pid > 0) {
        process_set_name(pid, name ? name : "proc");
    }
    return pid;
}

static int proc_runtime_init(unsigned int timer_irq) {
    int rc = process_init();
    if (rc != 0) {
        return rc;
    }
    sched_reset_pid();
    exception_set_dispatch(proc_trap);
    rc = timer_init(OA_PROCESS_TICK_HZ);
    if (rc != 0) {
        return rc;
    }
    timer_set_handler(proc_on_tick, 0);
    rc = timer_start();
    if (rc != 0) {
        return rc;
    }
    return timer_init_with_irq(timer_irq);
}

static void proc_start(void) {
    oa_pid_t first = process_first();
    if (first <= 0) {
        halt("proc start failed");
    }
    g_proc_boot_stub = 1;
    if (process_set_current(first) != 0) {
        g_proc_boot_stub = 0;
    }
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

    if (proc_runtime_init(boot->timer_irq) != 0) {
        halt("process init failed");
    }
    if (oa_app_start() != 0) {
        halt("app start failed");
    }
    proc_start();
}
