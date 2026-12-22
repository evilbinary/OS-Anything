/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_PMM_H
#define OA_PMM_H

typedef struct oa_mem_region oa_mem_region_t;
typedef struct oa_mem_map oa_mem_map_t;

int pmm_init(unsigned long start, unsigned long end);
int pmm_init_map(const oa_mem_map_t *map);
void *pmm_alloc(void);
void *pmm_alloc_contiguous(unsigned long pages);
void *pmm_alloc_contiguous_aligned(unsigned long pages,
                                   unsigned long align_pages);
void pmm_reserve_range(unsigned long base, unsigned long size);
void pmm_free(void *page);
void pmm_retain_page(unsigned long page);
void pmm_release_page(unsigned long page);
unsigned long pmm_free_count(void);
unsigned long pmm_page_size(void);

#endif
