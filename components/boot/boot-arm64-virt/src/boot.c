/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "kernel.h"

extern unsigned long long oa_boot_dtb;

void boot_main(void) {
    oa_boot_info_t info;
    info.dtb = (void *)oa_boot_dtb;
    info.dtb_size = 0;
    info.ram_base = 0x40000000UL;
    info.ram_size = 0x08000000UL;
    info.console = 0;
    info.platform_id = 0x0710;
    kernel_main(&info);
}
