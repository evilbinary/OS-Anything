/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * QEMU virt AArch64 platform boot information for the EL2 hypervisor.
 */

#include "hyp_boot.h"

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

void hyp_boot_main(void *dtb) {
    if (dtb) {
        g_boot_info.dtb_addr = (unsigned long)dtb;
    }
    hypervisor_main(&g_boot_info);
}
