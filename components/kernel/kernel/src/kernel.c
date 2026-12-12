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

extern char __kernel_end[];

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
    (void)frame;
    serial_puts("[oa] sync exception\n");
    cpu_halt();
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

    serial_init();
    serial_puts("[oa] kernel\n");

    if (exception_init() != 0) {
        halt("exception init failed");
    }
    if (irq_init() != 0) {
        halt("irq init failed");
    }
    serial_puts("[oa] irq ready\n");

    unsigned long ram_start = boot->ram_base;
    if ((unsigned long)__kernel_end > ram_start) {
        ram_start = (unsigned long)__kernel_end;
    }
    unsigned long ram_end = boot->ram_base + boot->ram_size;
    if (pmm_init(ram_start, ram_end) != 0) {
        halt("pmm init failed");
    }
    serial_puts("[oa] pmm ok, free pages=");
    serial_putu(pmm_free_count());
    serial_putc('\n');

    void *probe = pmm_alloc();
    if (!probe) {
        halt("pmm alloc failed");
    }
    *(volatile unsigned long *)probe = 0x4f41524b33353638UL;
    if (*(volatile unsigned long *)probe != 0x4f41524b33353638UL) {
        halt("pmm readback failed");
    }
    pmm_free(probe);
    serial_puts("[oa] pmm alloc ok\n");

    if (mmu_init() != 0 || mmu_enable() != 0) {
        halt("mmu init failed");
    }
    serial_puts("[oa] mmu ok\n");

    if (oa_board_init() != 0) {
        halt("board init failed");
    }

    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();
    if (timer_backend_init() != 0) {
        halt("timer init failed");
    }

    exception_set_dispatch(irq_entry);
    exception_irq_enable();
    serial_puts("[oa] timer irq 4 Hz\n");

    for (;;) {
        cpu_wfi();
    }
}
