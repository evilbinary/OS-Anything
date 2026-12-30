/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host-simulated address spaces.  The user VA window 0x48000000-0x48800000
 * is mapped once by the simulator bootstrap, so simulated virtual addresses
 * are directly dereferenceable host pointers.  Per-space metadata tracks
 * the anonymous mmap page range 0x48600000-0x48800000.
 */

#include "aspace.h"

#ifdef _WIN32
#include <windows.h>
#endif

#define SIM_ASPACE_MAX 64
#define SIM_MMAP_BASE 0x48600000UL
#define SIM_MMAP_END 0x48800000UL
#define SIM_PAGE_SIZE 4096UL
#define SIM_MMAP_PAGES ((SIM_MMAP_END - SIM_MMAP_BASE) / SIM_PAGE_SIZE)

typedef struct sim_aspace {
    int used;
    int id;
    unsigned char pages[SIM_MMAP_PAGES];
} sim_aspace_t;

static sim_aspace_t g_spaces[SIM_ASPACE_MAX];
static sim_aspace_t *g_current;
static int g_next_id = 1;
static oa_aspace_fill_t g_fill;
static oa_aspace_tlb_hook_t g_tlb_hook;

static void zero_range(unsigned long va, unsigned long size) {
    unsigned char *p = (unsigned char *)(unsigned long)va;
    for (unsigned long i = 0; i < size; i++) {
        p[i] = 0;
    }
}

static void copy_range(void *dst, const void *src, unsigned long size) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned long i = 0; i < size; i++) {
        d[i] = s[i];
    }
}

void aspace_set_fill(oa_aspace_fill_t fn) {
    g_fill = fn;
}

void aspace_set_tlb_hook(oa_aspace_tlb_hook_t fn) {
    g_tlb_hook = fn;
}

void aspace_set_platform_map(const struct oa_mem_map *map) {
    (void)map;
}

oa_aspace_t aspace_create(void) {
    for (int i = 0; i < SIM_ASPACE_MAX; i++) {
        if (g_spaces[i].used) {
            continue;
        }
        sim_aspace_t *space = &g_spaces[i];
        space->used = 1;
        space->id = g_next_id++;
        for (unsigned long p = 0; p < SIM_MMAP_PAGES; p++) {
            space->pages[p] = 0;
        }
        return space;
    }
    return 0;
}

oa_aspace_t aspace_clone(oa_aspace_t space) {
    if (!space) {
        return 0;
    }
    sim_aspace_t *src = (sim_aspace_t *)space;
    sim_aspace_t *dst = (sim_aspace_t *)aspace_create();
    if (!dst) {
        return 0;
    }
    for (unsigned long p = 0; p < SIM_MMAP_PAGES; p++) {
        dst->pages[p] = src->pages[p];
    }
    return dst;
}

int aspace_handle_fault(oa_aspace_t space, unsigned long va) {
    (void)space;
    (void)va;
    return -22;
}

int aspace_protect_code(oa_aspace_t space) {
    (void)space;
#if defined(_WIN32) && (defined(__aarch64__) || defined(_M_ARM64))
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
    __builtin___clear_cache((char *)(unsigned long)0x51000000UL,
                            (char *)(unsigned long)0x54000000UL);
#endif
    return 0;
}

int aspace_protect(oa_aspace_t space, unsigned long va, unsigned long size,
                   unsigned long prot) {
    (void)space;
    (void)va;
    (void)size;
    (void)prot;
    return 0;
}

int aspace_mmap_private(oa_aspace_t space, unsigned long va,
                        unsigned long size) {
    (void)space;
    (void)va;
    (void)size;
    return 0;
}

int aspace_map_page(oa_aspace_t space, unsigned long va,
                    unsigned long pa, unsigned long prot, int shared) {
    (void)space;
    (void)prot;
    (void)shared;
    if (va < SIM_MMAP_BASE || va + SIM_PAGE_SIZE > SIM_MMAP_END || !pa) {
        return -22;
    }
    copy_range((void *)va, (const void *)pa, SIM_PAGE_SIZE);
    return 0;
}

unsigned long aspace_mmap_alloc(oa_aspace_t space, unsigned long pages) {
    if (!space || pages == 0 || pages > SIM_MMAP_PAGES) {
        return 0;
    }
    sim_aspace_t *s = (sim_aspace_t *)space;
    for (unsigned long start = 0; start + pages <= SIM_MMAP_PAGES; start++) {
        int ok = 1;
        for (unsigned long i = 0; i < pages; i++) {
            if (s->pages[start + i]) {
                ok = 0;
                break;
            }
        }
        if (!ok) {
            continue;
        }
        unsigned long va = SIM_MMAP_BASE + start * SIM_PAGE_SIZE;
        for (unsigned long i = 0; i < pages; i++) {
            s->pages[start + i] = 1;
            if (g_fill) {
                unsigned long page_va = va + i * SIM_PAGE_SIZE;
                unsigned long pa = g_fill(space, page_va);
                if (pa) {
                    void *dst = (void *)(unsigned long)page_va;
                    if (g_fill && space) {
                        copy_range(dst, (const void *)(unsigned long)pa,
                                   SIM_PAGE_SIZE);
                    }
                } else {
                    zero_range(page_va, SIM_PAGE_SIZE);
                }
            } else {
                zero_range(va + i * SIM_PAGE_SIZE, SIM_PAGE_SIZE);
            }
        }
        return va;
    }
    return 0;
}

int aspace_map(oa_aspace_t space, unsigned long va, unsigned long pa,
               unsigned long size, unsigned long flags) {
    (void)space;
    (void)flags;
    if (!pa || !size) {
        return -22;
    }
    if ((va & (SIM_PAGE_SIZE - 1UL)) || (size & (SIM_PAGE_SIZE - 1UL))) {
        return -22;
    }
    if (va < SIM_MMAP_BASE || va + size > SIM_MMAP_END) {
        return -22;
    }
    copy_range((void *)(unsigned long)va, (const void *)(unsigned long)pa,
               size);
    return 0;
}

int aspace_map_shared(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size, unsigned long prot) {
    return aspace_map(space, va, pa, size, prot);
}

int aspace_map_device(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size) {
    return aspace_map(space, va, pa, size, 0);
}

unsigned long aspace_map_phys(oa_aspace_t space, unsigned long pa,
                              unsigned long size, oa_aspace_map_type_t type) {
    (void)space;
    (void)size;
    (void)type;
    return pa;
}

int aspace_unmap_phys(oa_aspace_t space, unsigned long va, unsigned long size) {
    (void)space;
    (void)va;
    (void)size;
    return 0;
}

static unsigned long range_pages(unsigned long va, unsigned long size) {
    if (va < SIM_MMAP_BASE || va >= SIM_MMAP_END) {
        return 0;
    }
    unsigned long end = va + size;
    if (end > SIM_MMAP_END || end < va) {
        end = SIM_MMAP_END;
    }
    return (end - va + SIM_PAGE_SIZE - 1UL) / SIM_PAGE_SIZE;
}

int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size) {
    if (!space) {
        return -22;
    }
    if ((va & (SIM_PAGE_SIZE - 1UL)) || (size == 0)) {
        return -22;
    }
    unsigned long pages = range_pages(va, size);
    if (pages == 0) {
        return -22;
    }
    sim_aspace_t *s = (sim_aspace_t *)space;
    unsigned long start = (va - SIM_MMAP_BASE) / SIM_PAGE_SIZE;
    for (unsigned long i = 0; i < pages && start + i < SIM_MMAP_PAGES; i++) {
        s->pages[start + i] = 0;
    }
    return 0;
}

int aspace_unmap_page(oa_aspace_t space, unsigned long va) {
    return aspace_unmap(space, va, SIM_PAGE_SIZE);
}

unsigned long aspace_translate(oa_aspace_t space, unsigned long va) {
    (void)space;
    return va;
}

unsigned long aspace_memory_bytes(oa_aspace_t space) {
    if (!space) {
        return 0;
    }
    sim_aspace_t *s = (sim_aspace_t *)space;
    unsigned long count = 0;
    for (unsigned long i = 0; i < SIM_MMAP_PAGES; i++) {
        count += s->pages[i];
    }
    return count * SIM_PAGE_SIZE;
}

int aspace_switch(oa_aspace_t space) {
    if (!space) {
        return -22;
    }
    g_current = (sim_aspace_t *)space;
    if (g_tlb_hook) {
        g_tlb_hook(0, 0);
    }
    return 0;
}

int aspace_destroy(oa_aspace_t space) {
    if (!space) {
        return -22;
    }
    sim_aspace_t *s = (sim_aspace_t *)space;
    if (s == g_current) {
        return -16;
    }
    if (!s->used) {
        return -22;
    }
    s->used = 0;
    return 0;
}

oa_aspace_t aspace_current(void) {
    return g_current;
}
