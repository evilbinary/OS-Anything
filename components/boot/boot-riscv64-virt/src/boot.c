/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU RISC-V 64 virt board glue (OpenSBI default firmware, S-mode).
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

extern char __kernel_end[];

#define RISCV_RAM_BASE 0x80000000UL
#define RISCV_RAM_SIZE 0x08000000UL /* QEMU -m 128M */
#define RISCV_MMIO_BASE 0x00000000UL
#define RISCV_MMIO_SIZE 0x80000000UL

#define RISCV_UART0_BASE 0x10000000UL
#define RISCV_PLIC_BASE 0x0c000000UL
#define RISCV_CLINT_BASE 0x02000000UL
#define RISCV_TIMER_IRQ 0U
#define RISCV_UART_IRQ 10U
#define RISCV_TIMER_HZ 10000000UL

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end < RISCV_RAM_BASE ||
        kernel_end >= RISCV_RAM_BASE + RISCV_RAM_SIZE) {
        kernel_end = RISCV_RAM_BASE + 0x00300000UL;
    }

    g_memmap[0].base = RISCV_RAM_BASE;
    g_memmap[0].size = kernel_end - RISCV_RAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = RISCV_RAM_BASE + RISCV_RAM_SIZE - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = RISCV_MMIO_BASE;
    g_mmu_regions[0].size = RISCV_MMIO_SIZE;
    g_mmu_regions[0].type = OA_MEM_MMIO;
    g_mmu_regions[1].base = RISCV_RAM_BASE;
    g_mmu_regions[1].size = RISCV_RAM_SIZE;
    g_mmu_regions[1].type = OA_MEM_USABLE;

    info.ram_base = RISCV_RAM_BASE;
    info.ram_size = RISCV_RAM_SIZE;
    info.platform_id = 0x5256;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 2;
    info.uart_base = RISCV_UART0_BASE;
    info.uart_clock = 0;
    info.gicd_base = RISCV_PLIC_BASE;
    info.gicc_base = RISCV_CLINT_BASE;
    info.timer_irq = RISCV_TIMER_IRQ;
    info.uart_irq = RISCV_UART_IRQ;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    oa_boot_banner(info.ram_size, RISCV_TIMER_HZ);
    serial_puts("platform riscv-virt-qemu\n");
    kernel_main(&info);
}
