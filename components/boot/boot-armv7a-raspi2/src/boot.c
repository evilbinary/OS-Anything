/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU raspi2b / BCM2836 (Cortex-A7 ARMv7-A) board glue.
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

#define RASPI2_RAM_BASE 0x00000000UL
#define RASPI2_RAM_SIZE 0x3F000000UL /* 1008 MiB below the peripheral window */
#define RASPI2_PERIPH_BASE 0x3F000000UL
#define RASPI2_PERIPH_SIZE 0x01000000UL
#define RASPI2_LOCAL_BASE 0x40000000UL
#define RASPI2_LOCAL_SIZE 0x00100000UL

#define RASPI2_PM_BASE (RASPI2_PERIPH_BASE + 0x00100000UL)
#define RASPI2_UART0_BASE 0x3F201000UL
#define RASPI2_UART_CLOCK 48000000UL
#define RASPI2_LEGACY_IC_BASE 0x3F00B200UL
#define RASPI2_TIMER_IRQ 0U
#define RASPI2_UART_IRQ 57U

extern char __kernel_end[];

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[3];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end < RASPI2_RAM_BASE ||
        kernel_end >= RASPI2_RAM_BASE + RASPI2_RAM_SIZE) {
        kernel_end = RASPI2_RAM_BASE + 0x00100000UL;
    }

    g_memmap[0].base = RASPI2_RAM_BASE;
    g_memmap[0].size = kernel_end - RASPI2_RAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = RASPI2_RAM_BASE + RASPI2_RAM_SIZE - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = RASPI2_RAM_BASE;
    g_mmu_regions[0].size = RASPI2_RAM_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;
    g_mmu_regions[1].base = RASPI2_PERIPH_BASE;
    g_mmu_regions[1].size = RASPI2_PERIPH_SIZE;
    g_mmu_regions[1].type = OA_MEM_MMIO;
    g_mmu_regions[2].base = RASPI2_LOCAL_BASE;
    g_mmu_regions[2].size = RASPI2_LOCAL_SIZE;
    g_mmu_regions[2].type = OA_MEM_MMIO;

    info.ram_base = RASPI2_RAM_BASE;
    info.ram_size = RASPI2_RAM_SIZE;
    info.platform_id = 0x2836;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 3;
    info.uart_base = RASPI2_UART0_BASE;
    info.uart_clock = RASPI2_UART_CLOCK;
    info.gicd_base = RASPI2_LOCAL_BASE;
    info.gicc_base = RASPI2_LEGACY_IC_BASE;
    info.timer_irq = RASPI2_TIMER_IRQ;
    info.uart_irq = RASPI2_UART_IRQ;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    unsigned long freq = 0;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(freq));
    oa_boot_banner(info.ram_size, freq);
    serial_puts("platform raspi2-qemu\n");
    kernel_main(&info);
}

int oa_board_poweroff(void) {
    /* BCM2836 PM watchdog: RSTS=halt partition 63, RSTC=full reset. */
    volatile unsigned int *pm = (volatile unsigned int *)RASPI2_PM_BASE;
    pm[0x20 / 4] = 0x5A000555U; /* PM_RSTS: halt */
    pm[0x1C / 4] = 0x5A000020U; /* PM_RSTC: full reset */
    return 1;
}
