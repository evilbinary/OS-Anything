/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_ASPACE_H
#define OA_ASPACE_H

#include "user_layout.h"
#include "aspace_map_type.h"

typedef void *oa_aspace_t;
typedef unsigned long (*oa_aspace_fill_t)(oa_aspace_t space, unsigned long va);

void aspace_set_fill(oa_aspace_fill_t fn);
typedef void (*oa_aspace_tlb_hook_t)(unsigned int asid,
                                     unsigned int cpu_mask);
void aspace_set_tlb_hook(oa_aspace_tlb_hook_t fn);

/* Boot-provided platform map (same one used by mmu_init).  Kept by pointer:
 * aspace overrides only MMIO ranges on top of the default kernel identity
 * mapping, so framebuffer/device pages keep Device attributes. */
struct oa_mem_map;
void aspace_set_platform_map(const struct oa_mem_map *map);

#define OA_SIGNAL_TRAMPOLINE_VA 0x481FF000UL
#define OA_SIGNAL_SIGRETURN 50

#define OA_PROT_READ 0x1UL
#define OA_PROT_WRITE 0x2UL
#define OA_PROT_EXEC 0x4UL
/* aspace_map_shared(): map normal non-cacheable (DMA/GPU coherent). */
#define OA_PROT_NOCACHE 0x100UL

oa_aspace_t aspace_create(void);
oa_aspace_t aspace_clone(oa_aspace_t space);
int aspace_handle_fault(oa_aspace_t space, unsigned long va);
int aspace_protect_code(oa_aspace_t space);
int aspace_protect(oa_aspace_t space, unsigned long va, unsigned long size,
                   unsigned long prot);
int aspace_mmap_private(oa_aspace_t space, unsigned long va,
                        unsigned long size);
int aspace_map_page(oa_aspace_t space, unsigned long va,
                    unsigned long pa, unsigned long prot, int shared);
unsigned long aspace_mmap_alloc(oa_aspace_t space, unsigned long pages);
int aspace_map(oa_aspace_t space, unsigned long va, unsigned long pa,
               unsigned long size, unsigned long flags);
int aspace_map_shared(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size, unsigned long prot);
int aspace_map_device(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size);
unsigned long aspace_map_phys(oa_aspace_t space, unsigned long pa,
                              unsigned long size, oa_aspace_map_type_t type);
int aspace_unmap_phys(oa_aspace_t space, unsigned long va, unsigned long size);
int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size);
int aspace_unmap_page(oa_aspace_t space, unsigned long va);
unsigned long aspace_translate(oa_aspace_t space, unsigned long va);
unsigned long aspace_memory_bytes(oa_aspace_t space);
int aspace_switch(oa_aspace_t space);
int aspace_destroy(oa_aspace_t space);
oa_aspace_t aspace_current(void);

#endif
