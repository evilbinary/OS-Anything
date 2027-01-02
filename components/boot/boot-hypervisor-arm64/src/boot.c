/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * QEMU virt AArch64 platform boot information for the EL2 hypervisor.
 */

#include "hyp_boot.h"
#include "boot_fdt.h"
#include "serial.h"

extern void hypervisor_main(const oa_hyp_boot_info_t *info);

static oa_hyp_boot_info_t g_boot_info = {
    .ram_base = 0x40000000UL,
    .linux_load_addr = 0x40200000UL,
    .linux_mem_base = 0x40200000UL,
    .linux_mem_size = 0x3FE00000UL,
    .dtb_addr = 0x43F00000UL,
    .initrd_addr = 0x44000000UL,
    .uart_base = 0x09000000UL,
    .uart_clock = 24000000UL,
};

static void boot_puthex(unsigned long value) {
    serial_puts("0x");
    serial_puthex(value);
}

void hyp_boot_main(void *dtb) {
    if (dtb) {
        g_boot_info.dtb_addr = (unsigned long)dtb;
    }

    serial_init_with_base(g_boot_info.uart_base, g_boot_info.uart_clock);
    serial_puts("\n[hyp] EL2 boot\n");
    serial_puts("[hyp] dtb=");
    boot_puthex(g_boot_info.dtb_addr);
    serial_putc('\n');

    if (boot_fdt_patch((void *)g_boot_info.dtb_addr,
                       g_boot_info.linux_mem_base,
                       g_boot_info.linux_mem_size) != 0) {
        serial_puts("[hyp] fatal: FDT patch failed\n");
        for (;;) {
            __asm__ volatile("wfi");
        }
    }
    serial_puts("[hyp] fdt memory patched\n");
    boot_fdt_log_chosen((void *)g_boot_info.dtb_addr);

    hypervisor_main(&g_boot_info);
}
