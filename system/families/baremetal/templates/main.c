/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "sched.h"
#include "timer.h"
#include "uart.h"
#include "exception.h"
#include "irq.h"
#include "intc.h"
#include "cpu.h"
#include "pmm.h"
#include "mmu.h"
#include "loader.h"
#include "process.h"
#include "timer_arm_generic.h"

#define OA_TASKS 2
#define OA_STACK_SIZE 8192
#define OA_TICKS 8

extern char __kernel_end[];
extern const unsigned char oa_user_elf[];
extern const unsigned long oa_user_elf_size;

static unsigned char g_user_kstack[OA_TASKS][OA_STACK_SIZE] __attribute__((aligned(16)));
static oa_task_t g_tasks[OA_TASKS];
static unsigned long long g_user_tick[8];

static void on_tick(void *arg) {
    (void)arg;
}

void *svc_entry(void *frame) {
    unsigned long *f = (unsigned long *)frame;
    unsigned long nr = f[0];

    if (nr == 0) {
        uart_puts((const char *)f[1]);
        f[0] = 0;
    } else if (nr == 1) {
        uart_puts("[oa] user exit\n");
        cpu_halt();
    } else if (nr == 2) {
        int pid = process_current();
        unsigned long long tick = timer_ticks();
        if (pid > 0 && pid < 8 && g_user_tick[pid] != tick) {
            g_user_tick[pid] = tick;
            uart_puts("[pid ");
            uart_putu((unsigned long long)pid);
            uart_puts("] EL0\n");
        }
        f[0] = 0;
    } else {
        f[0] = (unsigned long)-1;
    }
    return frame;
}

void *irq_entry(void *frame) {
    unsigned int irq = intc_ack();
    if (irq >= 1020) {
        return frame;
    }

    irq_dispatch(irq);
    intc_eoi(irq);

    if (timer_ticks() >= OA_TICKS) {
        uart_puts("[oa] done\n");
        cpu_halt();
    }

    int cur = process_current();
    if (cur > 0) {
        process_set_frame(cur, frame);
    }

    int cur_task = cur > 0 ? cur - 1 : -1;
    sched_on_tick((int)timer_ticks(), cur_task);
    int next = sched_pick_next((int)timer_ticks(), cur_task);
    if (next >= 0) {
        int pid = next + 1;
        process_set_current(pid);
        return process_frame(pid);
    }
    return frame;
}

void kernel_main(void) {
    uart_init();
    uart_puts("[oa] arm64 virt kernel\n");

    if (exception_init() != 0) {
        uart_puts("[oa] exception_init failed\n");
        cpu_halt();
    }
    if (irq_init() != 0) {
        uart_puts("[oa] irq_init failed\n");
        cpu_halt();
    }

    if (pmm_init((unsigned long)__kernel_end, 0x48000000UL) != 0) {
        uart_puts("[oa] pmm_init failed\n");
        cpu_halt();
    }
    void *p0 = pmm_alloc();
    void *p1 = pmm_alloc();
    void *p2 = pmm_alloc();
    if (!p0 || !p1 || !p2) {
        uart_puts("[oa] pmm_alloc failed\n");
        cpu_halt();
    }
    *(volatile unsigned long *)p0 = 0x1122334455667788UL;
    *(volatile unsigned long *)p1 = 0x8877665544332211UL;
    if (*(volatile unsigned long *)p0 != 0x1122334455667788UL ||
        *(volatile unsigned long *)p1 != 0x8877665544332211UL) {
        uart_puts("[oa] pmm readback failed\n");
        cpu_halt();
    }
    pmm_free(p2);
    uart_puts("[oa] pmm ok, free pages=");
    uart_putu(pmm_free_count());
    uart_putc('\n');

    if (mmu_init() != 0 || mmu_enable() != 0) {
        uart_puts("[oa] mmu init failed\n");
        cpu_halt();
    }
    uart_puts("[oa] mmu ok, translate=");
    uart_putu(mmu_translate((unsigned long)p0));
    uart_putc('\n');

    oa_loaded_image_t image;
    if (loader_load(oa_user_elf, oa_user_elf_size, &image) != 0) {
        uart_puts("[oa] loader_load failed\n");
        cpu_halt();
    }
    uart_puts("[oa] ELF entry=");
    uart_putu(image.entry);
    uart_puts(", segments=");
    uart_putu((unsigned long long)image.segments);
    uart_putc('\n');

    if (process_init() != 0) {
        uart_puts("[oa] process_init failed\n");
        cpu_halt();
    }
    for (int i = 0; i < OA_TASKS; i++) {
        g_tasks[i].id = i;
        g_tasks[i].arrival = 0;
        g_tasks[i].work = 1;
        g_tasks[i].remaining = 1000000;
        g_tasks[i].started = 0;
        g_tasks[i].first_run = 0;
        g_tasks[i].completion = 0;

        void *user_top = (void *)(0x48300000UL + (unsigned long)i * 0x80000UL);
        if (process_create((void (*)(void *))image.entry,
                           0,
                           user_top,
                           g_user_kstack[i],
                           sizeof(g_user_kstack[i])) < 0) {
            uart_puts("[oa] process_create failed\n");
            cpu_halt();
        }
    }
    uart_puts("[oa] processes=");
    uart_putu((unsigned long long)process_count());
    uart_putc('\n');

    sched_init(g_tasks, OA_TASKS);
    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();

    if (timer_arm_generic_init() != 0) {
        uart_puts("[oa] timer_arm_generic_init failed\n");
        cpu_halt();
    }

    exception_set_dispatch(irq_entry);
    uart_puts("[oa] timer IRQ 4 Hz, scheduling user processes\n");
    exception_irq_enable();

    cpu_halt();
}
