/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Minimal RK3568 Z96A bring-up template:
 * UART -> GICv3 -> PMM/MMU -> generic timer PPI 27.
 * The full shell/process stack comes after the first serial+timer milestone.
 */

#include "serial.h"
#include "exception.h"
#include "irq.h"
#include "intc.h"
#include "cpu.h"
#include "pmm.h"
#include "mmu.h"
#include "timer.h"
#include "timer_arm_generic.h"
#include "block.h"

extern char __kernel_end[];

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
    serial_puts("\n");
    cpu_halt();
}

void kernel_main(void) {
    serial_init();
    serial_puts("[oa] rk3568 z96a bring-up\n");
    serial_puts("[oa] uart2 0xfe660000 1500000 8n1\n");

    if (exception_init() != 0) {
        halt("exception init failed");
    }
    if (irq_init() != 0) {
        halt("gicv3 init failed");
    }
    serial_puts("[oa] gicv3 ready\n");

    if (pmm_init((unsigned long)__kernel_end, 0x48000000UL) != 0) {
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

    if (block_init() != 0) {
        halt("emmc init failed");
    }
    serial_puts("[oa] emmc capacity=");
    serial_putu(block_capacity());
    serial_putc('\n');
    unsigned char sector[512] __attribute__((aligned(16)));
    if (block_read(0, 1, sector) != 0) {
        halt("emmc read failed");
    }
    serial_puts("[oa] emmc read ok\n");

    timer_init(4);
    timer_set_handler(on_tick, 0);
    timer_start();
    if (timer_arm_generic_init() != 0) {
        halt("timer init failed");
    }

    exception_set_dispatch(irq_entry);
    exception_irq_enable();
    serial_puts("[oa] timer irq 4 Hz\n");

    for (;;) {
        cpu_wfi();
    }
}
