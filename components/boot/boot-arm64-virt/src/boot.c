/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

extern unsigned long long oa_boot_dtb;
extern char __kernel_end[];

#define BOOT_MEM_REGIONS 4

static oa_mem_region_t g_memmap[BOOT_MEM_REGIONS];

static unsigned int be32(const unsigned char *p) {
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) | p[3];
}

void boot_main(void) {
    oa_boot_info_t info = {0};
    unsigned long count = 0;
    unsigned long ram_base = 0x40000000UL;
    unsigned long ram_size = 0x40000000UL; /* QEMU virt profiles use 1 GiB */

    g_memmap[count].base = ram_base;
    g_memmap[count].size = ram_size;
    g_memmap[count].type = OA_MEM_USABLE;
    count++;

    unsigned long dtb_size = 0;
    if (oa_boot_dtb) {
        const unsigned char *fdt = (const unsigned char *)(unsigned long)oa_boot_dtb;
        if (be32(fdt) == 0xD00DFEEDU) {
            dtb_size = be32(fdt + 4);
        }
    }

    unsigned long kernel_end = (unsigned long)__kernel_end;
    if (kernel_end > ram_base && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = ram_base;
        g_memmap[count].size = kernel_end - ram_base;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }
    if (dtb_size && count < BOOT_MEM_REGIONS) {
        g_memmap[count].base = (unsigned long)oa_boot_dtb;
        g_memmap[count].size = dtb_size;
        g_memmap[count].type = OA_MEM_RESERVED;
        count++;
    }

    info.dtb = (void *)oa_boot_dtb;
    info.dtb_size = dtb_size;
    info.ram_base = ram_base;
    info.ram_size = ram_size;
    info.console = 0;
    info.platform_id = 0x0710;
    info.memmap.regions = g_memmap;
    info.memmap.count = count;
    info.uart_base = 0x09000000UL;
    info.uart_clock = 24000000UL;
    info.gicd_base = 0x08000000UL;
    info.gicc_base = 0x08010000UL;
    info.timer_irq = 30;
    info.uart_irq = 33;
    info.psci_smc = 0;
    info.mpidr_shift = 0;
    info.smp_start_cpus = 2;

    serial_init_with_base(info.uart_base, info.uart_clock);
    unsigned long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    oa_boot_banner(info.ram_size, freq);
    kernel_main(&info);
}
