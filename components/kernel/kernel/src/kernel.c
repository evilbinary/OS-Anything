/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Generic baremetal kernel.  Board specifics arrive through oa_boot_info_t and
 * through the selected driver components; this file contains no board MMIO
 * addresses.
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

#if defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64) || \
    defined(__x86_64__) || (defined(__riscv) && __riscv_xlen == 32) || \
    defined(__XTENSA__)
#include "context.h"
#endif

static void kernel_sched_tick(void) __attribute__((unused));

__attribute__((weak)) int oa_board_init(void) {
    return 0;
}

static void on_tick(void *arg) {
    (void)arg;
    unsigned long long ticks = timer_ticks();
    if ((ticks & 3ULL) == 0) {
        serial_puts("[oa] tick ");
        serial_putu(ticks);
        serial_putc('\n');
    }
    kernel_sched_tick();
}

void *irq_entry(void *frame) {
    unsigned int irq = intc_ack();
    if (irq < 1020) {
        irq_dispatch(irq);
        intc_eoi(irq);
    }
    return frame;
}

void *sync_entry(void *frame) {
#if defined(__aarch64__)
    (void)frame;
    unsigned long esr;
    unsigned long elr;
    unsigned long far;
    __asm__ volatile("mrs %0, esr_el1" : "=r"(esr));
    __asm__ volatile("mrs %0, elr_el1" : "=r"(elr));
    __asm__ volatile("mrs %0, far_el1" : "=r"(far));
    serial_puts("[oa] sync exception esr=0x");
    serial_puthex(esr);
    serial_puts(" elr=0x");
    serial_puthex(elr);
    serial_puts(" far=0x");
    serial_puthex(far);
    serial_putc('\n');
    cpu_halt();
#else
    (void)frame;
    serial_puts("[oa] sync exception\n");
    cpu_halt();
    return frame;
#endif
}

static void halt(const char *message) {
    serial_puts("[oa] ");
    serial_puts(message);
    serial_putc('\n');
    cpu_halt();
}

#if defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64) || \
    defined(__x86_64__) || (defined(__riscv) && __riscv_xlen == 32) || \
    defined(__XTENSA__)
#if defined(__x86_64__) || (defined(__riscv) && __riscv_xlen == 32) || \
    defined(__XTENSA__)
#define OA_CONTEXT_SELFTEST_FLAGS OA_CONTEXT_FLAG_NONE
#else
#define OA_CONTEXT_SELFTEST_FLAGS OA_CONTEXT_FLAG_FPU
#endif
static unsigned char g_ctx_stack_a[4096] __attribute__((aligned(16)));
static unsigned char g_ctx_stack_b[4096] __attribute__((aligned(16)));
static oa_context_t g_ctx_root;
static oa_context_t g_ctx_a;
static oa_context_t g_ctx_b;

static void context_task_a(void *arg) {
    (void)arg;
    serial_puts("[oa] context A\n");
    context_switch(g_ctx_b);
}

static void context_task_b(void *arg) {
    (void)arg;
    serial_puts("[oa] context B\n");
    context_switch(g_ctx_root);
}

static void context_selftest(void) {
    if (context_init() != OA_CONTEXT_OK) {
        halt("context_init failed");
    }
    g_ctx_root = context_current();
    if (!g_ctx_root || context_capacity() < 1) {
        halt("context root failed");
    }
    if (context_create(context_task_a, 0, g_ctx_stack_a,
                       sizeof(g_ctx_stack_a), OA_CONTEXT_SELFTEST_FLAGS,
                       &g_ctx_a) != OA_CONTEXT_OK ||
        context_create(context_task_b, 0, g_ctx_stack_b,
                       sizeof(g_ctx_stack_b), OA_CONTEXT_SELFTEST_FLAGS,
                       &g_ctx_b) != OA_CONTEXT_OK) {
        halt("context_create failed");
    }
    context_switch(g_ctx_a);
    if (context_destroy(g_ctx_a) != OA_CONTEXT_OK ||
        context_destroy(g_ctx_b) != OA_CONTEXT_OK) {
        halt("context_destroy failed");
    }
    if (context_destroy(context_current()) != OA_CONTEXT_EBUSY) {
        halt("context current destroy not rejected");
    }
    serial_puts("[oa] context ok, capacity=");
    serial_putu(context_capacity());
    serial_puts(" caps=0x");
    serial_puthex(context_caps());
    serial_putc('\n');
}
#endif

#if defined(__XTENSA__) || (defined(__riscv) && __riscv_xlen == 32)
#define OA_SCHED_TASKS 3
static unsigned char g_sched_stack[OA_SCHED_TASKS][4096]
    __attribute__((aligned(16)));
static oa_context_t g_sched_ctx[OA_SCHED_TASKS];
static unsigned int g_sched_current;
static int g_sched_started;

static void sched_task(void *arg) {
    volatile unsigned long spin = (unsigned long)arg;
    for (;;) {
        spin++;
    }
}

static void sched_print(unsigned int id) {
    serial_puts("[oa] sched ");
    serial_putc((char)('A' + id));
    serial_putc('\n');
}

static void kernel_sched_start(void) {
    if (!context_current()) {
        if (context_init() != OA_CONTEXT_OK) {
            halt("sched context_init failed");
        }
    }
    for (unsigned int i = 0; i < OA_SCHED_TASKS; i++) {
        if (context_create(sched_task, (void *)(unsigned long)i,
                           g_sched_stack[i], sizeof(g_sched_stack[i]),
                           OA_CONTEXT_FLAG_NONE,
                           &g_sched_ctx[i]) != OA_CONTEXT_OK) {
            halt("sched context_create failed");
        }
    }
    g_sched_current = 0;
    g_sched_started = 1;
    sched_print(0);
    context_switch(g_sched_ctx[0]);
}

static void kernel_sched_tick(void) {
    if (!g_sched_started) {
        return;
    }
    unsigned int next = (g_sched_current + 1U) % OA_SCHED_TASKS;
    g_sched_current = next;
    sched_print(next);
    context_switch(g_sched_ctx[next]);
}
#else
static void kernel_sched_start(void) {
}

static void kernel_sched_tick(void) {
}
#endif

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

#if defined(__aarch64__) || (defined(__riscv) && __riscv_xlen == 64) || \
    defined(__x86_64__) || (defined(__riscv) && __riscv_xlen == 32) || \
    defined(__XTENSA__)
    context_selftest();
#endif

    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();
    if (timer_init_with_irq(boot->timer_irq) != 0) {
        halt("timer init failed");
    }

    exception_set_dispatch(irq_entry);
    exception_irq_enable();
    serial_puts("[oa] timer irq 4 Hz\n");

    kernel_sched_start();

    for (;;) {
        cpu_wfi();
    }
}
