/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host physical page allocator for the simulated kernel.  On Windows the
 * arena is reserved below 2 GiB so legacy kernel fields that store page
 * addresses in 'unsigned long' keep working on LLP64.
 */

#include "pmm.h"

#include <stddef.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#define SIM_PMM_PAGES 16384UL /* 64 MiB */
#define SIM_PAGE_SIZE 4096UL

#if defined(_WIN32)
#define SIM_PMM_LOW_BASE ((unsigned char *)0x30000000UL)
#endif

static unsigned char *g_pages;
static unsigned char g_used[SIM_PMM_PAGES];
static unsigned short g_refs[SIM_PMM_PAGES];
static unsigned long g_free_pages;
static int g_ready;

static int pmm_ensure(void) {
    if (g_ready) {
        return 0;
    }
#ifdef _WIN32
    void *mem = VirtualAlloc(SIM_PMM_LOW_BASE, SIM_PMM_PAGES * SIM_PAGE_SIZE,
                             MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!mem) {
        mem = VirtualAlloc(NULL, SIM_PMM_PAGES * SIM_PAGE_SIZE,
                           MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
#else
    void *mem = mmap(NULL, SIM_PMM_PAGES * SIM_PAGE_SIZE,
                     PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) {
        mem = 0;
    }
#endif
    if (!mem) {
        return -12;
    }
    g_pages = (unsigned char *)mem;
    for (unsigned long i = 0; i < SIM_PMM_PAGES; i++) {
        g_used[i] = 0;
        g_refs[i] = 0;
    }
    g_free_pages = SIM_PMM_PAGES;
    g_ready = 1;
    return 0;
}

static unsigned long page_index(void *ptr) {
    if (!g_pages || (unsigned char *)ptr < g_pages) {
        return ~0UL;
    }
    unsigned long off = (unsigned long)((unsigned char *)ptr - g_pages);
    if ((off & (SIM_PAGE_SIZE - 1UL)) != 0) {
        return ~0UL;
    }
    unsigned long index = off / SIM_PAGE_SIZE;
    return index < SIM_PMM_PAGES ? index : ~0UL;
}

int pmm_init(unsigned long start, unsigned long end) {
    (void)start;
    (void)end;
    return pmm_ensure();
}

int pmm_init_map(const oa_mem_map_t *map) {
    (void)map;
    return pmm_ensure();
}

void *pmm_alloc(void) {
    if (pmm_ensure() != 0) {
        return 0;
    }
    for (unsigned long i = 0; i < SIM_PMM_PAGES; i++) {
        if (g_used[i]) {
            continue;
        }
        g_used[i] = 1;
        g_refs[i] = 1;
        g_free_pages--;
        unsigned char *page = g_pages + i * SIM_PAGE_SIZE;
        for (unsigned long j = 0; j < SIM_PAGE_SIZE; j += sizeof(unsigned long)) {
            *(unsigned long *)(page + j) = 0;
        }
        return page;
    }
    return 0;
}

void *pmm_alloc_contiguous(unsigned long pages) {
    return pmm_alloc_contiguous_aligned(pages, 1);
}

void *pmm_alloc_contiguous_aligned(unsigned long pages,
                                   unsigned long align_pages) {
    if (pmm_ensure() != 0 || pages == 0) {
        return 0;
    }
    if (align_pages == 0) {
        align_pages = 1;
    }
    for (unsigned long start = 0; start + pages <= SIM_PMM_PAGES;
         start += align_pages) {
        int ok = 1;
        for (unsigned long i = 0; i < pages; i++) {
            if (g_used[start + i]) {
                ok = 0;
                break;
            }
        }
        if (!ok) {
            continue;
        }
        for (unsigned long i = 0; i < pages; i++) {
            g_used[start + i] = 1;
            g_refs[start + i] = 1;
            g_free_pages--;
        }
        unsigned char *base = g_pages + start * SIM_PAGE_SIZE;
        for (unsigned long i = 0; i < pages * SIM_PAGE_SIZE;
             i += sizeof(unsigned long)) {
            *(unsigned long *)(base + i) = 0;
        }
        return base;
    }
    return 0;
}

void pmm_reserve_range(unsigned long base, unsigned long size) {
    (void)base;
    (void)size;
}

void pmm_free(void *page) {
    unsigned long index = page_index(page);
    if (index >= SIM_PMM_PAGES || !g_used[index]) {
        return;
    }
    if (g_refs[index] > 1) {
        g_refs[index]--;
        return;
    }
    g_used[index] = 0;
    g_refs[index] = 0;
    g_free_pages++;
}

void pmm_retain_page(unsigned long page) {
    if (!g_pages) {
        return;
    }
    unsigned long index = (page - (unsigned long)g_pages) / SIM_PAGE_SIZE;
    if (index < SIM_PMM_PAGES && g_used[index]) {
        g_refs[index]++;
    }
}

void pmm_release_page(unsigned long page) {
    if (!g_pages) {
        return;
    }
    unsigned long index = (page - (unsigned long)g_pages) / SIM_PAGE_SIZE;
    if (index < SIM_PMM_PAGES && g_used[index]) {
        if (g_refs[index] > 1) {
            g_refs[index]--;
        } else {
            g_used[index] = 0;
            g_refs[index] = 0;
            g_free_pages++;
        }
    }
}

unsigned long pmm_free_count(void) {
    if (pmm_ensure() != 0) {
        return 0;
    }
    return g_free_pages;
}

unsigned long pmm_page_size(void) {
    return SIM_PAGE_SIZE;
}
