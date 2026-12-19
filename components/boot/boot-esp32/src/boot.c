/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32 (Xtensa LX6) board glue shared by QEMU (-kernel, IRAM) and hardware
 * (ESP-IDF bootloader app image, IROM/DROM/RAM or IRAM/DRAM segment layout).
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"
#include "string.h"

extern char __kernel_end[];
extern char __ram_base[];
extern char __ram_size[];

#define ESP32_UART0_BASE 0x3ff40000UL
#define ESP32_INTC_BASE 0x3ff00000UL

static oa_mem_region_t g_memmap[2];
static oa_mem_region_t g_mmu_regions[2];

static void esp32_disable_rwdt(void) {
    /* ESP32 classic RTC WDT: base 0x3ff48000, CONFIG0 +0x8c, WPROTECT +0xa4. */
    volatile unsigned int *wprotect =
        (volatile unsigned int *)(0x3ff48000UL + 0xa4UL);
    volatile unsigned int *config0 =
        (volatile unsigned int *)(0x3ff48000UL + 0x8cUL);
    *wprotect = 0x50d83aa1UL;
    *config0 &= ~((1UL << 31) | (1UL << 12));
    *wprotect = 0UL;
}

void boot_main(void) {
    oa_boot_info_t info = {0};
    int is_qemu = strcmp(OA_PLATFORM_ID, "esp32-qemu") == 0;
    unsigned long ram_base = (unsigned long)__ram_base;
    unsigned long ram_size = (unsigned long)__ram_size;
    unsigned long ram_end = ram_base + ram_size;
    unsigned long kernel_end = ((unsigned long)__kernel_end + 15UL) & ~15UL;

    if (ram_size == 0) {
        ram_base = 0x3ffb0000UL;
        ram_size = 0x2c000UL;
        ram_end = ram_base + ram_size;
    }
    if (kernel_end < ram_base || kernel_end >= ram_end) {
        kernel_end = ram_base + (ram_size / 2UL);
        kernel_end &= ~15UL;
    }

    g_memmap[0].base = ram_base;
    g_memmap[0].size = kernel_end - ram_base;
    g_memmap[0].type = OA_MEM_RESERVED;
    g_memmap[1].base = kernel_end;
    g_memmap[1].size = ram_end - kernel_end;
    g_memmap[1].type = OA_MEM_USABLE;

    g_mmu_regions[0].base = ram_base;
    g_mmu_regions[0].size = ram_size;
    g_mmu_regions[0].type = OA_MEM_USABLE;

    info.ram_base = ram_base;
    info.ram_size = ram_size;
    info.platform_id = is_qemu ? 0x455332UL : 0x455343UL;
    info.memmap.regions = g_memmap;
    info.memmap.count = 2;
    info.mmu_map.regions = g_mmu_regions;
    info.mmu_map.count = 1;
    info.uart_base = ESP32_UART0_BASE;
    info.uart_clock = 0;
    info.gicd_base = ESP32_INTC_BASE;
    info.gicc_base = 0;
    info.timer_irq = 1;
    info.uart_irq = 0;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 1;

    if (!is_qemu) {
        esp32_disable_rwdt();
    }
    serial_init_with_base(info.uart_base, info.uart_clock);
    oa_boot_banner(info.ram_size, 240000000UL);
    if (is_qemu) {
        serial_puts("[oa] esp32 qemu boot\n");
    } else {
        serial_puts("[oa] esp32 boot\n");
    }
    kernel_main(&info);
}
