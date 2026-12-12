/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * RK3568 board glue: build oa_boot_info_t, hand off to the generic kernel, and
 * provide the optional board hook.  All MMIO addresses stay in drivers.
 */

#include "kernel.h"
#include "serial.h"
#include "block.h"

extern unsigned long long oa_boot_dtb;

int oa_board_init(void) {
    serial_puts("[oa] rk3568 z96a bring-up\n");
    serial_puts("[oa] uart2 0xfe660000 1500000 8n1\n");

    if (block_init() != 0) {
        return -1;
    }
    serial_puts("[oa] emmc capacity=");
    serial_putu(block_capacity());
    serial_putc('\n');

    unsigned char sector[512] __attribute__((aligned(16)));
    if (block_read(0, 1, sector) != 0) {
        return -1;
    }
    serial_puts("[oa] emmc read ok\n");
    return 0;
}

void boot_main(void) {
    oa_boot_info_t info;
    info.dtb = (void *)oa_boot_dtb;
    info.dtb_size = 0;
    info.ram_base = 0x40000000UL;
    info.ram_size = 0x08000000UL;
    info.console = 0;
    info.platform_id = 0x3568;
    kernel_main(&info);
}
