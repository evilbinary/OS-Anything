/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly MMU: linear memory is identity mapped, so translation is a
 * no-op like the host simulator.
 */

#include "mmu.h"
#include "cpu.h"

struct oa_mem_map;

int mmu_init(const struct oa_mem_map *map) {
    (void)map;
    cpu_barrier();
    return 0;
}

int mmu_enable(void) {
    cpu_barrier();
    return 0;
}

int mmu_disable(void) {
    cpu_barrier();
    return 0;
}

unsigned long mmu_translate(unsigned long va) {
    return va;
}

unsigned long mmu_page_size(void) {
    return 4096;
}
