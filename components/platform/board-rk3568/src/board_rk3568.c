/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-16
 *
 * RK3568 Z96A kernel-side board init hook.
 *
 * The boot component only supplies oa_boot_info_t and enters kernel_main;
 * privileged board bring-up (UART20 bring-up log and eMMC probe) lives here
 * in the kernel domain so boot-rk3568 does not depend on driver interfaces.
 */

#include "serial.h"
#include "block.h"

int oa_board_init(void) {
    serial_puts("[oa] rk3568 z96a bring-up\n");
    serial_puts("[oa] uart2 0xfe660000 1500000 8n1\n");

    int dev = block_open(0);
    if (dev < 0) {
        return -1;
    }
    serial_puts("[oa] emmc capacity=");
    serial_putu(block_capacity(dev));
    serial_putc('\n');

    unsigned char sector[512] __attribute__((aligned(16)));
    if (block_read(dev, 0, 1, sector) != 0) {
        return -1;
    }
    serial_puts("[oa] emmc read ok\n");
    return 0;
}
