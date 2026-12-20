/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 */

#ifndef OA_MMU_H
#define OA_MMU_H

#include "kernel.h"

/* Short-descriptor TTBR0 walk attributes for an SMP Cortex-A7: inner/outer
 * Write-Back Write-Allocate, Inner Shareable (TTB_IRGN_WBWA | TTB_S |
 * TTB_NOS | TTB_RGN_OC_WBWA = 0x6a).  Bits [6:0] of TTBR0 are attributes,
 * not part of the 16 KiB-aligned table base. */
#define OA_MMU_TTB_FLAGS_SMP 0x6aUL

int mmu_init(const oa_mem_map_t *map);
int mmu_enable(void);
/* Clean+invalidate all data/unified cache levels (cache_v7.S). */
void mmu_cache_clean_invalidate_all(void);
int mmu_disable(void);
unsigned long mmu_translate(unsigned long va);
unsigned long mmu_page_size(void);

/* Fill a 16 KiB-aligned L1 table with the platform identity/device map. */
void mmu_fill_kernel_map(unsigned long *l1);

#endif
