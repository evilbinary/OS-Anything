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

    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();
    if (timer_init_with_irq(boot->timer_irq) != 0) {
        halt("timer init failed");
    }

    exception_set_dispatch(irq_entry);
    exception_irq_enable();
    serial_puts("[oa] timer irq 4 Hz\n");

    for (;;) {
        cpu_wfi();
    }
}
