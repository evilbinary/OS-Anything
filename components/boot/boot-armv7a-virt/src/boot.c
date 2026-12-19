/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * QEMU virt ARMv7-A (Cortex-A7) board glue for the OS-Anything microkernel.
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

#define VIRT_RAM_BASE 0x40000000UL
#define VIRT_RAM_SIZE 0x04000000UL /* 64 MiB, matching Luckfox RV1103 */
#define VIRT_MMIO_BASE 0x08000000UL
#define VIRT_MMIO_SIZE 0x03000000UL /* GIC + PL011 + virtio-mmio */
#define VIRT_UART_BASE 0x09000000UL
#define VIRT_UART_CLOCK 24000000UL
#define VIRT_GICD_BASE 0x08000000UL
#define VIRT_GICC_BASE 0x08010000UL
#define VIRT_TIMER_IRQ 30U /* GIC PPI 14: non-secure physical timer */
#define VIRT_UART_IRQ 33U   /* GIC SPI 1 */

extern char __kernel_end[];

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long kernel_end = (unsigned long)__kernel_end;
    if (kernel_end <= VIRT_RAM_BASE ||
        kernel_end >= VIRT_RAM_BASE + VIRT_RAM_SIZE) {
        kernel_end = VIRT_RAM_BASE + 0x00200000UL;
    }

    g_memmap[0].base = VIRT_RAM_BASE;
    g_memmap[0].size = VIRT_RAM_SIZE;
    g_memmap[0].type = OA_MEM_USABLE;
    g_memmap[1].base = VIRT_RAM_BASE;
    g_memmap[1].size = kernel_end - VIRT_RAM_BASE;
    g_memmap[1].type = OA_MEM_RESERVED;

    g_mmu_regions[0].base = VIRT_RAM_BASE;
    g_mmu_regions[0].size = VIRT_RAM_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;
    g_mmu_regions[1].base = VIRT_MMIO_BASE;
    g_mmu_regions[1].size = VIRT_MMIO_SIZE;
    g_mmu_regions[1].type = OA_MEM_MMIO;

    info.ram_base = VIRT_RAM_BASE;
    info.ram_size = VIRT_RAM_SIZE;
    info.platform_id = 0x0710;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 2;
    info.uart_base = VIRT_UART_BASE;
    info.uart_clock = VIRT_UART_CLOCK;
    info.gicd_base = VIRT_GICD_BASE;
    info.gicc_base = VIRT_GICC_BASE;
    info.timer_irq = VIRT_TIMER_IRQ;
    info.uart_irq = VIRT_UART_IRQ;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    unsigned long freq = 0;
    __asm__ volatile("mrc p15, 0, %0, c14, c0, 0" : "=r"(freq));
    oa_boot_banner(info.ram_size, freq);
    serial_puts("platform armv7-virt-qemu\n");
    kernel_main(&info);
}
