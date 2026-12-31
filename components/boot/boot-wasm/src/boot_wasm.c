/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly boot entry for the reused kernel-posix.  Mirrors boot-sim's
 * low-level setup: attach the embedded OAFS2 image to block-wasm, fill
 * oa_boot_info, print the component boot banner and call kernel_main().  The
 * whole system (kernel + user apps) is one wasm module; JS only instantiates
 * it and calls oa_wasm_main().
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"
#include "exception.h"
#include "block_wasm.h"

#define SIM_RAM_BASE 0x30000000UL
#define SIM_RAM_SIZE 0x04000000UL

extern const unsigned char sim_disk_work_image[];
extern const unsigned long sim_disk_work_image_offset;
extern const unsigned long sim_disk_work_image_size;

char vector_table[64];

static oa_boot_info_t g_boot_info;
static oa_mem_region_t g_memmap[1];
static oa_mem_region_t g_mmu_map[1];

static void boot_body(void *arg) {
    const oa_boot_info_t *info = (const oa_boot_info_t *)arg;
    kernel_main(info);
}

static void resume_body(void *arg) {
    (void)arg;
    oa_wasm_resume_console();
}

int oa_wasm_main(void) {
    block_wasm_attach(sim_disk_work_image, sim_disk_work_image_offset,
                      sim_disk_work_image_size);

    unsigned char *raw = (unsigned char *)&g_boot_info;
    for (unsigned long i = 0; i < sizeof(g_boot_info); i++) {
        raw[i] = 0;
    }
    g_memmap[0].base = SIM_RAM_BASE;
    g_memmap[0].size = SIM_RAM_SIZE;
    g_memmap[0].type = OA_MEM_USABLE;
    g_mmu_map[0].base = SIM_RAM_BASE;
    g_mmu_map[0].size = SIM_RAM_SIZE;
    g_mmu_map[0].type = OA_MEM_USABLE;
    g_boot_info.ram_base = SIM_RAM_BASE;
    g_boot_info.ram_size = SIM_RAM_SIZE;
    g_boot_info.platform_id = 0x5741534dUL; /* "WASM" */
    g_boot_info.memmap.regions = g_memmap;
    g_boot_info.memmap.count = 1;
    g_boot_info.mmu_map.regions = g_mmu_map;
    g_boot_info.mmu_map.count = 1;
    g_boot_info.smp_start_cpus = 1;

    oa_boot_banner(g_boot_info.ram_size, 0);
    return oa_wasm_boot_guard(boot_body, &g_boot_info);
}

int oa_wasm_resume_input(void) {
    return oa_wasm_boot_guard(resume_body, 0);
}
