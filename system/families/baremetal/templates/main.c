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
#include "timer_arm_generic.h"

extern char __kernel_end[];
extern const unsigned char oa_user_elf[];
extern const unsigned long oa_user_elf_size;

#define OA_TASKS 2
#define OA_STACK_SIZE 8192
#define OA_TICKS 8

static unsigned char g_stacks[OA_TASKS][OA_STACK_SIZE] __attribute__((aligned(16)));
static unsigned char g_user_kstack[OA_STACK_SIZE] __attribute__((aligned(16)));
static oa_task_t g_tasks[OA_TASKS];
static void *g_frames[OA_TASKS];
static int g_current = -1;

static void task_entry(void *arg) {
    int id = (int)(unsigned long)arg;
    for (;;) {
        uart_puts(id == 0 ? "[A] tick " : "[B] tick ");
        uart_putu(timer_ticks());
        uart_putc('\n');
        cpu_wfi();
    }
}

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
    } else {
        f[0] = (unsigned long)-1;
    }
    return frame;
}

static void run_user(void) {
    exception_irq_disable();
    oa_loaded_image_t img;
    if (loader_load(oa_user_elf, oa_user_elf_size, &img) != 0) {
        uart_puts("[oa] loader_load failed\n");
        cpu_halt();
    }
    uart_puts("[oa] ELF entry=");
    uart_putu(img.entry);
    uart_puts(", segments=");
    uart_putu((unsigned long long)img.segments);
    uart_putc('\n');

    void *frame = exception_frame_create_user((void (*)(void *))img.entry,
                                              0,
                                              g_user_kstack,
                                              sizeof(g_user_kstack),
                                              (void *)0x48200000UL,
                                              0x100000UL);
    exception_resume(frame);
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
        run_user();
    }

    if (g_current >= 0) {
        g_frames[g_current] = frame;
    }

    sched_on_tick((int)timer_ticks(), g_current);
    int next = sched_pick_next((int)timer_ticks(), g_current);
    if (next >= 0) {
        g_current = next;
        return g_frames[next];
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

    for (int i = 0; i < OA_TASKS; i++) {
        g_tasks[i].id = i;
        g_tasks[i].arrival = 0;
        g_tasks[i].work = 1;
        g_tasks[i].remaining = 1000000;
        g_tasks[i].started = 0;
        g_tasks[i].first_run = 0;
        g_tasks[i].completion = 0;
        g_frames[i] = exception_frame_create(task_entry,
                                             (void *)(unsigned long)i,
                                             g_stacks[i],
                                             sizeof(g_stacks[i]));
    }

    sched_init(g_tasks, OA_TASKS);
    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();

    if (timer_arm_generic_init() != 0) {
        uart_puts("[oa] timer_arm_generic_init failed\n");
        cpu_halt();
    }

    exception_set_dispatch(irq_entry);
    uart_puts("[oa] timer IRQ 4 Hz, scheduling A/B\n");
    exception_irq_enable();

    cpu_halt();
}
