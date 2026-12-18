/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * QEMU esp32c3 board glue (direct -kernel ELF boot, RISC-V 32).
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

extern char __kernel_end[];

#define ESP32C3_IRAM_BASE 0x4037c000UL
#define ESP32C3_IRAM_SIZE 0x64000UL
#define ESP32C3_IRAM_END (ESP32C3_IRAM_BASE + ESP32C3_IRAM_SIZE)
#define ESP32C3_UART0_BASE 0x60000000UL

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;
    if (kernel_end < ESP32C3_IRAM_BASE || kernel_end >= ESP32C3_IRAM_END) {
        kernel_end = ESP32C3_IRAM_BASE + 0x20000UL;
    }

    g_memmap[0].base = ESP32C3_IRAM_BASE;
    g_memmap[0].size = kernel_end - ESP32C3_IRAM_BASE;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = ESP32C3_IRAM_END - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = ESP32C3_IRAM_BASE;
    g_mmu_regions[0].size = ESP32C3_IRAM_SIZE;
    g_mmu_regions[0].type = OA_MEM_USABLE;

    info.ram_base = ESP32C3_IRAM_BASE;
    info.ram_size = ESP32C3_IRAM_SIZE;
    info.platform_id = 0x4333;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 1;
    info.uart_base = ESP32C3_UART0_BASE;
    info.uart_clock = 0;
    info.gicd_base = 0x600c2000UL;
    info.gicc_base = 0;
    info.timer_irq = 1;
    info.uart_irq = 0;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    serial_init_with_base(info.uart_base, info.uart_clock);
    oa_boot_banner(info.ram_size, 80000000UL);
    serial_puts("[oa] esp32-c3 qemu boot\n");
    kernel_main(&info);
}
