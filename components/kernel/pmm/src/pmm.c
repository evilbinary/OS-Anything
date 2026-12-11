/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "pmm.h"

#define PMM_BASE 0x40000000UL
#define PMM_SIZE (128UL * 1024UL * 1024UL)
#define PMM_PAGE 4096UL
#define PMM_PAGES (PMM_SIZE / PMM_PAGE)
#define PMM_WORDS ((PMM_PAGES + 63UL) / 64UL)

static unsigned long g_bitmap[PMM_WORDS];
static unsigned short g_refs[PMM_PAGES];

static void set_used(unsigned long page) {
    g_bitmap[page / 64] |= 1UL << (page % 64);
}

static void set_free(unsigned long page) {
    g_bitmap[page / 64] &= ~(1UL << (page % 64));
}

static int is_free(unsigned long page) {
    return (g_bitmap[page / 64] & (1UL << (page % 64))) == 0;
}

int pmm_init(unsigned long start, unsigned long end) {
    if (start < PMM_BASE) {
        start = PMM_BASE;
    }
    if (end > PMM_BASE + PMM_SIZE) {
        end = PMM_BASE + PMM_SIZE;
    }
    start = (start + PMM_PAGE - 1) & ~(PMM_PAGE - 1);
    end &= ~(PMM_PAGE - 1);
    if (start >= end) {
        return -22;
    }

    for (unsigned long i = 0; i < PMM_WORDS; i++) {
        g_bitmap[i] = ~0UL;
    }
    for (unsigned long i = 0; i < PMM_PAGES; i++) {
        g_refs[i] = 0;
    }
    for (unsigned long addr = start; addr < end; addr += PMM_PAGE) {
        set_free((addr - PMM_BASE) / PMM_PAGE);
    }
    return 0;
}

void *pmm_alloc(void) {
    for (unsigned long page = 0; page < PMM_PAGES; page++) {
        if (is_free(page)) {
            set_used(page);
            g_refs[page] = 1;
            return (void *)(PMM_BASE + page * PMM_PAGE);
        }
    }
    return 0;
}

void pmm_free(void *page) {
    unsigned long addr = (unsigned long)page;
    if (addr < PMM_BASE || addr >= PMM_BASE + PMM_SIZE) {
        return;
    }
    if ((addr & (PMM_PAGE - 1)) != 0) {
        return;
    }
    unsigned long index = (addr - PMM_BASE) / PMM_PAGE;
    g_refs[index] = 0;
    set_free(index);
}

void pmm_retain_page(unsigned long page) {
    if (page < PMM_BASE || page >= PMM_BASE + PMM_SIZE ||
        (page & (PMM_PAGE - 1)) != 0) {
        return;
    }
    unsigned long index = (page - PMM_BASE) / PMM_PAGE;
    if (g_refs[index] > 0) {
        g_refs[index]++;
    }
}

void pmm_release_page(unsigned long page) {
    if (page < PMM_BASE || page >= PMM_BASE + PMM_SIZE ||
        (page & (PMM_PAGE - 1)) != 0) {
        return;
    }
    unsigned long index = (page - PMM_BASE) / PMM_PAGE;
    if (g_refs[index] == 0) {
        return;
    }
    g_refs[index]--;
    if (g_refs[index] == 0) {
        set_free(index);
    }
}

unsigned long pmm_free_count(void) {
    unsigned long count = 0;
    for (unsigned long page = 0; page < PMM_PAGES; page++) {
        if (is_free(page)) {
            count++;
        }
    }
    return count;
}

unsigned long pmm_page_size(void) {
    return PMM_PAGE;
}
