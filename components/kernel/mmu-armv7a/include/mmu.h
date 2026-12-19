/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 */

#ifndef OA_MMU_H
#define OA_MMU_H

#include "kernel.h"

int mmu_init(const oa_mem_map_t *map);
int mmu_enable(void);
int mmu_disable(void);
unsigned long mmu_translate(unsigned long va);
unsigned long mmu_page_size(void);

/* Fill a 16 KiB-aligned L1 table with the platform identity/device map. */
void mmu_fill_kernel_map(unsigned long *l1);

#endif
