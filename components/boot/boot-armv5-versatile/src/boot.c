/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU Versatile/PB ARMv5TE (ARM926EJ-S) board glue: supply a normalized RAM
 * map, MMIO map and PL011/PL190/SP804 platform facts to the generic kernel.
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

#define VERSATILE_RAM_BASE 0x00000000UL
#define VERSATILE_RAM_SIZE 0x08000000UL
#define VERSATILE_PERIPH_BASE 0x10000000UL
#define VERSATILE_PERIPH_SIZE 0x00200000UL

#define VERSATILE_UART0_BASE 0x101F1000UL
#define VERSATILE_UART_CLOCK 24000000UL
#define VERSATILE_VIC_BASE 0x10140000UL
#define VERSATILE_TIMER_IRQ 4U
#define VERSATILE_UART_IRQ 12U
#define VERSATILE_SP804_CLOCK 1000000UL

extern char __kernel_end[];

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end < VERSATILE_RAM_BASE ||
        kernel_end >= VERSATILE_RAM_BASE + VERSATILE_RAM_SIZE) {
        kernel_end = VERSATILE_RAM_BASE + 0x00100000UL;
    }

    g_memmap[0].base = VERSATILE_RAM_BASE;
    g_memmap[0].size = kernel_end - VERSATILE_RAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = VERSATILE_RAM_BASE + VERSATILE_RAM_SIZE - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = VERSATILE_RAM_BASE;
    g_mmu_regions[0].size = VERSATILE_RAM_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;
    g_mmu_regions[1].base = VERSATILE_PERIPH_BASE;
    g_mmu_regions[1].size = VERSATILE_PERIPH_SIZE;
    g_mmu_regions[1].type = OA_MEM_MMIO;

    info.ram_base = VERSATILE_RAM_BASE;
    info.ram_size = VERSATILE_RAM_SIZE;
    info.platform_id = 0x0926;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 2;
    info.uart_base = VERSATILE_UART0_BASE;
    info.uart_clock = VERSATILE_UART_CLOCK;
    info.gicd_base = VERSATILE_VIC_BASE;
    info.gicc_base = 0;
    info.timer_irq = VERSATILE_TIMER_IRQ;
    info.uart_irq = VERSATILE_UART_IRQ;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    oa_boot_banner(info.ram_size, VERSATILE_SP804_CLOCK);
    serial_puts("platform versatilepb-qemu\n");
    kernel_main(&info);
}
