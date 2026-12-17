/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU pc (i440fx) x86 32-bit board glue (PVH direct boot, ring 0).
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

extern char __kernel_end[];

#define X86_RAM_BASE 0x00000000UL
#define X86_RAM_SIZE 0x08000000UL /* QEMU -m 128M */
#define X86_LOW_MAP_SIZE 0x10000000UL
#define X86_APIC_BASE 0xFEE00000UL
#define X86_APIC_SIZE 0x00200000UL

#define X86_COM1_BASE 0x000003F8UL
#define X86_TIMER_IRQ 0U
#define X86_UART_IRQ 4U
#define X86_PIT_HZ 1193182UL

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end < X86_RAM_BASE ||
        kernel_end >= X86_RAM_BASE + X86_RAM_SIZE) {
        kernel_end = X86_RAM_BASE + 0x00200000UL;
    }

    g_memmap[0].base = X86_RAM_BASE;
    g_memmap[0].size = kernel_end - X86_RAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = X86_RAM_BASE + X86_RAM_SIZE - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = X86_RAM_BASE;
    g_mmu_regions[0].size = X86_LOW_MAP_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;
    g_mmu_regions[1].base = X86_APIC_BASE;
    g_mmu_regions[1].size = X86_APIC_SIZE;
    g_mmu_regions[1].type = OA_MEM_MMIO;

    info.ram_base = X86_RAM_BASE;
    info.ram_size = X86_RAM_SIZE;
    info.platform_id = 0x0386;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 2;
    info.uart_base = X86_COM1_BASE;
    info.uart_clock = 0;
    info.gicd_base = 0;
    info.gicc_base = 0;
    info.timer_irq = X86_TIMER_IRQ;
    info.uart_irq = X86_UART_IRQ;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    oa_boot_banner(info.ram_size, X86_PIT_HZ);
    serial_puts("platform x86-qemu\n");
    kernel_main(&info);
}
