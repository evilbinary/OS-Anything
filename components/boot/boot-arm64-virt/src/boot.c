/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "kernel.h"

extern unsigned long long oa_boot_dtb;

static oa_mem_region_t g_memmap[1];

static unsigned int be32(const unsigned char *p) {
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) |
           ((unsigned int)p[2] << 8) | p[3];
}

void boot_main(void) {
    oa_boot_info_t info;
    g_memmap[0].base = 0x40000000UL;
    g_memmap[0].size = 0x40000000UL; /* QEMU virt profiles use 1 GiB */
    g_memmap[0].type = OA_MEM_USABLE;

    unsigned long dtb_size = 0;
    if (oa_boot_dtb) {
        const unsigned char *fdt = (const unsigned char *)(unsigned long)oa_boot_dtb;
        if (be32(fdt) == 0xD00DFEEDU) {
            dtb_size = be32(fdt + 4);
        }
    }

    info.dtb = (void *)oa_boot_dtb;
    info.dtb_size = dtb_size;
    info.ram_base = g_memmap[0].base;
    info.ram_size = g_memmap[0].size;
    info.console = 0;
    info.platform_id = 0x0710;
    info.memmap.regions = g_memmap;
    info.memmap.count = 1;
    kernel_main(&info);
}
