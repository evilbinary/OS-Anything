/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_MMU_H
#define OA_MMU_H

struct oa_mem_map;

int mmu_init(const struct oa_mem_map *map);
int mmu_enable(void);
int mmu_disable(void);
unsigned long mmu_translate(unsigned long va);
unsigned long mmu_page_size(void);

#endif
