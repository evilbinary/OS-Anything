/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * Dynamic physical page allocator.  It consumes a normalized memory map from
 * boot; it never parses DTB/ACPI itself.  Bitmap and refcount storage are
 * placed after the kernel image and reserved before allocation starts.
 */

#include "pmm.h"
#include "kernel.h"

#define PMM_PAGE 4096UL
#define PMM_WORD_BITS (sizeof(unsigned long) * 8UL)

static unsigned long g_base;
static unsigned long g_end;
static unsigned long g_pages;
static unsigned long *g_bitmap;
static unsigned short *g_refs;
static unsigned long g_next_hint;

static unsigned long align_up(unsigned long value) {
    return (value + PMM_PAGE - 1) & ~(PMM_PAGE - 1);
}

static unsigned long align_down(unsigned long value) {
    return value & ~(PMM_PAGE - 1);
}

static void set_used(unsigned long index) {
    g_bitmap[index / PMM_WORD_BITS] |= 1UL << (index % PMM_WORD_BITS);
}

static void set_free(unsigned long index) {
    g_bitmap[index / PMM_WORD_BITS] &= ~(1UL << (index % PMM_WORD_BITS));
}

static int is_free(unsigned long index) {
    return (g_bitmap[index / PMM_WORD_BITS] &
            (1UL << (index % PMM_WORD_BITS))) == 0;
}

static void mark_range(unsigned long base, unsigned long size, int used) {
    if (size == 0) {
        return;
    }
    unsigned long start = base;
    unsigned long end = base + size;
    if (end < start) {
        end = ~0UL;
    }
    if (start < g_base) {
        start = g_base;
    }
    if (end > g_end) {
        end = g_end;
    }
    start = used ? align_down(start) : align_up(start);
    end = used ? align_up(end) : align_down(end);
    if (end > g_end) {
        end = g_end;
    }
    for (unsigned long addr = start; addr < end; addr += PMM_PAGE) {
        unsigned long index = (addr - g_base) / PMM_PAGE;
        if (used) {
            set_used(index);
            g_refs[index] = 1;
        } else {
            set_free(index);
            g_refs[index] = 0;
        }
    }
}

static int overlaps_reserved(const oa_mem_region_t *regions,
                             unsigned long count,
                             unsigned long base, unsigned long size) {
    unsigned long end = base + size;
    for (unsigned long i = 0; i < count; i++) {
        if (regions[i].type == OA_MEM_USABLE || regions[i].size == 0) {
            continue;
        }
        unsigned long region_end = regions[i].base + regions[i].size;
        if (base < region_end && end > regions[i].base) {
            return 1;
        }
    }
    return 0;
}

static unsigned long find_metadata(const oa_mem_region_t *regions,
                                   unsigned long count,
                                   unsigned long meta_size) {
    for (unsigned long i = 0; i < count; i++) {
        if (regions[i].type != OA_MEM_USABLE || regions[i].size == 0) {
            continue;
        }
        unsigned long start = align_up(regions[i].base);
        unsigned long end = align_down(regions[i].base + regions[i].size);
        if (start + meta_size > end) {
            continue;
        }
        for (unsigned long addr = start; addr + meta_size <= end;
             addr += PMM_PAGE) {
            if (!overlaps_reserved(regions, count, addr, meta_size)) {
                return addr;
            }
        }
    }
    return ~0UL;
}

int pmm_init_map(const oa_mem_map_t *map) {
    if (!map || !map->regions || map->count == 0) {
        return -22;
    }
    const oa_mem_region_t *regions = map->regions;
    unsigned long count = map->count;

    unsigned long base = ~0UL;
    unsigned long end = 0;
    for (unsigned long i = 0; i < count; i++) {
        if (regions[i].type != OA_MEM_USABLE || regions[i].size == 0) {
            continue;
        }
        unsigned long region_end = regions[i].base + regions[i].size;
        if (region_end < regions[i].base) {
            continue;
        }
        if (regions[i].base < base) {
            base = regions[i].base;
        }
        if (region_end > end) {
            end = region_end;
        }
    }
    if (base == ~0UL || end <= base) {
        return -22;
    }
    base = align_down(base);
    end = align_up(end);
    if (end <= base) {
        return -22;
    }

    g_base = base;
    g_end = end;
    g_pages = (g_end - g_base) / PMM_PAGE;

    unsigned long words = (g_pages + PMM_WORD_BITS - 1UL) / PMM_WORD_BITS;
    unsigned long bitmap_bytes = words * sizeof(unsigned long);
    unsigned long refs_bytes = g_pages * sizeof(unsigned short);
    unsigned long meta_size = bitmap_bytes + refs_bytes;
    unsigned long meta = find_metadata(regions, count, meta_size);
    if (meta == ~0UL || meta < g_base || meta + meta_size > g_end) {
        return -22;
    }

    g_bitmap = (unsigned long *)meta;
    g_refs = (unsigned short *)(meta + bitmap_bytes);
    for (unsigned long i = 0; i < words; i++) {
        g_bitmap[i] = ~0UL;
    }
    for (unsigned long i = 0; i < g_pages; i++) {
        g_refs[i] = 0;
    }

    for (unsigned long i = 0; i < count; i++) {
        if (regions[i].type == OA_MEM_USABLE) {
            mark_range(regions[i].base, regions[i].size, 0);
        }
    }
    for (unsigned long i = 0; i < count; i++) {
        if (regions[i].type != OA_MEM_USABLE) {
            mark_range(regions[i].base, regions[i].size, 1);
        }
    }
    mark_range(meta, meta_size, 1);
    g_next_hint = 0;
    return 0;
}

int pmm_init(unsigned long start, unsigned long end) {
    oa_mem_region_t region;
    region.base = start;
    region.size = end > start ? end - start : 0;
    region.type = OA_MEM_USABLE;
    oa_mem_map_t map;
    map.regions = &region;
    map.count = 1;
    return pmm_init_map(&map);
}

void pmm_reserve_range(unsigned long base, unsigned long size) {
    if (size == 0 || g_bitmap == 0) {
        return;
    }
    mark_range(base, size, 1);
}

void *pmm_alloc(void) {
    if (g_pages == 0) {
        return 0;
    }
    unsigned long start = g_next_hint;
    if (start >= g_pages) {
        start = 0;
    }
    for (unsigned long n = 0; n < g_pages; n++) {
        unsigned long index = start + n;
        if (index >= g_pages) {
            index -= g_pages;
        }
        if (is_free(index)) {
            set_used(index);
            g_refs[index] = 1;
            g_next_hint = index + 1 < g_pages ? index + 1 : 0;
            return (void *)(g_base + index * PMM_PAGE);
        }
    }
    return 0;
}

void pmm_free(void *page) {
    unsigned long addr = (unsigned long)page;
    if (addr < g_base || addr >= g_end || (addr & (PMM_PAGE - 1)) != 0) {
        return;
    }
    unsigned long index = (addr - g_base) / PMM_PAGE;
    g_refs[index] = 0;
    set_free(index);
    if (index < g_next_hint) {
        g_next_hint = index;
    }
}

void pmm_retain_page(unsigned long page) {
    if (page < g_base || page >= g_end || (page & (PMM_PAGE - 1)) != 0) {
        return;
    }
    unsigned long index = (page - g_base) / PMM_PAGE;
    if (g_refs[index] > 0) {
        g_refs[index]++;
    }
}

void pmm_release_page(unsigned long page) {
    if (page < g_base || page >= g_end || (page & (PMM_PAGE - 1)) != 0) {
        return;
    }
    unsigned long index = (page - g_base) / PMM_PAGE;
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
    for (unsigned long index = 0; index < g_pages; index++) {
        if (is_free(index)) {
            count++;
        }
    }
    return count;
}

unsigned long pmm_page_size(void) {
    return PMM_PAGE;
}

unsigned long long mk_phys(void *ptr) {
    return (unsigned long long)(unsigned long)ptr;
}

void *pmm_alloc_contiguous(unsigned long pages) {
    return pmm_alloc_contiguous_aligned(pages, 1);
}

void *pmm_alloc_contiguous_aligned(unsigned long pages,
                                   unsigned long align_pages) {
    if (pages == 0) {
        return 0;
    }
    if (align_pages == 0 || (align_pages & (align_pages - 1)) != 0) {
        align_pages = 1;
    }
    unsigned long run = 0;
    unsigned long start = 0;
    for (unsigned long index = 0; index < g_pages; index++) {
        if (is_free(index)) {
            if (run == 0) {
                start = index;
            }
            run++;
            if (run >= pages) {
                /* Allow the aligned allocation to start inside a longer
                 * free run and account for g_base's page-index offset. */
                unsigned long aligned = start;
                unsigned long misalign =
                    ((g_base / PMM_PAGE) + aligned) % align_pages;
                if (misalign != 0) {
                    aligned += align_pages - misalign;
                }
                if (aligned + pages <= index + 1UL) {
                    for (unsigned long i = 0; i < pages; i++) {
                        set_used(aligned + i);
                        g_refs[aligned + i] = 1;
                    }
                    return (void *)(g_base + aligned * PMM_PAGE);
                }
            }
        } else {
            run = 0;
        }
    }
    return 0;
}
