/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ARMv7-A per-process address space using VMSA short descriptors.
 *
 * Each address space keeps:
 *   - a 16 KiB-aligned L1 table (static pool) seeded with the kernel identity
 *     and device sections from mmu-armv7a;
 *   - two pages holding eight 1 KiB L2 tables for the four 2 MiB user regions
 *     (code, stack, data, mmap), each mapped with 4 KiB small pages;
 *   - on-demand L2 tables for the 32 MiB borrowed-physical window;
 *   - bitmap/protection metadata for demand-paged mmap pages.
 *
 * Each address space owns an 8-bit ASID carried in CP15 CONTEXTIDR, matching
 * the non-global (nG) user page descriptors.  Page-table updates invalidate
 * the ASID locally and, for CPUs that have run the ASID, through the common
 * TLB shootdown hook (an IPI-invalidated pending bitmap in the microkernel).
 * Address space switches only update TTBR0/CONTEXTIDR and do not flush
 * global TLB state.
 */

#include "aspace.h"
#include "pmm.h"
#include "mmu.h"
#include "cpu.h"
#include "string.h"

#define OA_ASPACE_CPUS 4
#define OA_ASPACE_MAX_L1 24
#define OA_REGION_SIZE OA_USER_REGION_SIZE

/* Short-descriptor bits (ARMv7-A, SCTLR.TRE=0). */
#define OA_L1_TYPE_TABLE 0x1UL
#define OA_L1_TYPE_SECTION 0x2UL
#define OA_L2_TYPE_PAGE 0x2UL
#define OA_PAGE_XN 0x1UL
#define OA_ATTR_CB (0x3UL << 2)
#define OA_ATTR_B (0x1UL << 2)
#define OA_ATTR_S (1UL << 10)
#define OA_ATTR_NG (1UL << 11)
#define OA_ATTR_AP_KERNEL_RW (0x1UL << 4) /* AP[2:0]=001: PL1 RW, PL0 none */
#define OA_ATTR_AP_USER_RW (0x3UL << 4)   /* AP[2:0]=011: PL1/PL0 RW */
#define OA_ATTR_AP_RO ((0x3UL << 4) | (1UL << 9)) /* AP[2:0]=111: RO */

#define OA_PAGE_KERNEL_RW (OA_L2_TYPE_PAGE | OA_ATTR_CB | OA_ATTR_AP_KERNEL_RW | OA_ATTR_S | OA_ATTR_NG)
#define OA_PAGE_USER_RW (OA_L2_TYPE_PAGE | OA_PAGE_XN | OA_ATTR_CB | OA_ATTR_AP_USER_RW | OA_ATTR_S | OA_ATTR_NG)
#define OA_PAGE_USER_RWX (OA_L2_TYPE_PAGE | OA_ATTR_CB | OA_ATTR_AP_USER_RW | OA_ATTR_S | OA_ATTR_NG)
#define OA_PAGE_DEVICE_USER (OA_L2_TYPE_PAGE | OA_PAGE_XN | OA_ATTR_B | OA_ATTR_AP_USER_RW | OA_ATTR_S | OA_ATTR_NG)

#define OA_CODE_VA OA_USER_CODE_BASE
#define OA_STACK_VA OA_USER_STACK_BASE
#define OA_DATA_VA OA_USER_DATA_BASE
#define OA_MMAP_BASE OA_USER_MMAP_BASE
#define OA_MMAP_SIZE OA_USER_MMAP_SIZE
#define OA_MMAP_PAGES (OA_MMAP_SIZE / 4096UL)
#define OA_PHYS_MAP_BASE OA_USER_PHYS_BASE
#define OA_PHYS_MAP_SIZE OA_USER_PHYS_SIZE
#define OA_PHYS_MAP_PAGES (OA_PHYS_MAP_SIZE / 4096UL)
#define OA_PHYS_MAP_TABLES (OA_PHYS_MAP_SIZE / 0x100000UL)
#define OA_USER_L2_TABLES 8

typedef struct oa_aspace_impl {
    int used;
    unsigned int asid;
    int l1_slot;
    unsigned long l1_pa;
    unsigned long l2_pages[2];
    unsigned long phys_l2[OA_PHYS_MAP_TABLES];
    unsigned char mmap_bitmap[OA_MMAP_PAGES / 8];
    unsigned char mmap_prot[OA_MMAP_PAGES];
    unsigned char mmap_shared[OA_MMAP_PAGES];
    unsigned long resident_pages;
    unsigned int code_ro;
    struct oa_aspace_impl *next;
} oa_aspace_impl_t;

static oa_aspace_impl_t *g_spaces;
static oa_aspace_impl_t *g_free_spaces;
static oa_aspace_impl_t *g_current[OA_ASPACE_CPUS];
static oa_aspace_fill_t g_fill;
static oa_aspace_tlb_hook_t g_tlb_hook;
static unsigned long g_l1_pool[OA_ASPACE_MAX_L1][4096]
    __attribute__((aligned(16384)));
static unsigned char g_l1_used[OA_ASPACE_MAX_L1];
static unsigned char g_asid_used[256];
static unsigned char g_asid_cpus[256];

extern void *oa_paging_alloc(unsigned long owner, unsigned long va, int write)
    __attribute__((weak));
extern int oa_paging_owns(const void *page) __attribute__((weak));
extern void oa_paging_release(void *page) __attribute__((weak));

static void *aspace_alloc_page(unsigned long owner, unsigned long va, int write) {
    if (oa_paging_alloc) {
        void *page = oa_paging_alloc(owner, va, write);
        if (page) {
            return page;
        }
    }
    return pmm_alloc();
}

static void aspace_release_page(unsigned long pa) {
    if (oa_paging_owns && oa_paging_release && oa_paging_owns((void *)pa)) {
        oa_paging_release((void *)pa);
        return;
    }
    pmm_release_page(pa);
}

static unsigned int aspace_cpu_slot(void) {
    unsigned int id = cpu_id();
    return id < OA_ASPACE_CPUS ? id : 0;
}

static unsigned int aspace_alloc_asid(void) {
    for (unsigned int asid = 1; asid < 256; asid++) {
        if (!g_asid_used[asid]) {
            g_asid_used[asid] = 1;
            g_asid_cpus[asid] = 0;
            return asid;
        }
    }
    return 0;
}

static void aspace_free_asid(unsigned int asid) {
    if (asid > 0 && asid < 256) {
        g_asid_used[asid] = 0;
        g_asid_cpus[asid] = 0;
    }
}

static void tlb_flush_all_local(void) {
    unsigned long zero = 0;
    __asm__ volatile("mcr p15, 0, %0, c8, c7, 0" :: "r"(zero) : "memory");
    cpu_barrier();
}

/* Targeted TLB shootdown: invalidate one address space by ASID, locally and
 * through the TLB hook on every remote CPU recorded in g_asid_cpus[]. */
static void aspace_tlb_flush_asid(unsigned int asid) {
    if (asid == 0 || asid >= 256) {
        cpu_barrier();
        tlb_flush_all_local();
        return;
    }
    unsigned int self = aspace_cpu_slot();
    unsigned int remote = 0;
    for (unsigned int cpu = 0; cpu < OA_ASPACE_CPUS; cpu++) {
        if (cpu != self && (g_asid_cpus[asid] & (1u << cpu)) != 0) {
            remote |= 1u << cpu;
        }
    }
    /* Make prior PTE stores visible before issuing TLB maintenance. */
    cpu_barrier();
    if (g_tlb_hook) {
        if (remote != 0) {
            g_tlb_hook(asid, remote);
        }
        __asm__ volatile("mcr p15, 0, %0, c8, c7, 2"
                         :: "r"(asid) : "memory");
    } else {
        /* No IPI hook: fall back to inner-shareable broadcast invalidate. */
        __asm__ volatile("mcr p15, 0, %0, c8, c3, 2"
                         :: "r"(asid) : "memory");
    }
    cpu_barrier();
}

static int mmap_reserved(const oa_aspace_impl_t *space, unsigned long index) {
    return (space->mmap_bitmap[index / 8] >> (index % 8)) & 1U;
}

static void mmap_set(oa_aspace_impl_t *space, unsigned long index) {
    space->mmap_bitmap[index / 8] |= (unsigned char)(1U << (index % 8));
}

static void mmap_clear(oa_aspace_impl_t *space, unsigned long index) {
    space->mmap_bitmap[index / 8] &= (unsigned char)~(1U << (index % 8));
}

static unsigned long *l1_table(const oa_aspace_impl_t *space) {
    return (unsigned long *)(space ? space->l1_pa : 0);
}

static unsigned long *l2_table(oa_aspace_impl_t *space, unsigned int table) {
    if (!space || table >= OA_USER_L2_TABLES) {
        return 0;
    }
    unsigned long page = space->l2_pages[table / 4];
    if (!page) {
        return 0;
    }
    return (unsigned long *)(page + (unsigned long)(table % 4) * 1024UL);
}

/* Return which 1 MiB user table owns va, or -1 if va is not a user region. */
static int user_table_index(unsigned long va) {
    if (va >= OA_CODE_VA && va < OA_CODE_VA + OA_REGION_SIZE) {
        return (int)((va - OA_CODE_VA) >> 20);
    }
    if (va >= OA_STACK_VA && va < OA_STACK_VA + OA_REGION_SIZE) {
        return 2 + (int)((va - OA_STACK_VA) >> 20);
    }
    if (va >= OA_DATA_VA && va < OA_DATA_VA + OA_REGION_SIZE) {
        return 4 + (int)((va - OA_DATA_VA) >> 20);
    }
    if (va >= OA_MMAP_BASE && va < OA_MMAP_BASE + OA_MMAP_SIZE) {
        return 6 + (int)((va - OA_MMAP_BASE) >> 20);
    }
    return -1;
}

static unsigned long *user_pte(oa_aspace_impl_t *space, unsigned long va) {
    int table = user_table_index(va);
    if (table < 0) {
        return 0;
    }
    unsigned long *l2 = l2_table(space, (unsigned int)table);
    if (!l2) {
        return 0;
    }
    return &l2[(va >> 12) & 0xFFUL];
}

static unsigned long *phys_pte(oa_aspace_impl_t *space, unsigned long va,
                               int create) {
    if (!space || va < OA_PHYS_MAP_BASE ||
        va >= OA_PHYS_MAP_BASE + OA_PHYS_MAP_SIZE) {
        return 0;
    }
    unsigned long offset = va - OA_PHYS_MAP_BASE;
    unsigned long table = offset >> 20;
    if (table >= OA_PHYS_MAP_TABLES) {
        return 0;
    }
    unsigned long l2_pa = space->phys_l2[table];
    if (!l2_pa) {
        if (!create) {
            return 0;
        }
        void *page = pmm_alloc();
        if (!page) {
            return 0;
        }
        memset(page, 0, 4096);
        l2_pa = (unsigned long)page;
        space->phys_l2[table] = l2_pa;
        unsigned long *l1 = l1_table(space);
        l1[(OA_PHYS_MAP_BASE >> 20) + table] =
            (l2_pa & 0xFFFFFC00UL) | OA_L1_TYPE_TABLE;
    }
    unsigned long *l2 = (unsigned long *)l2_pa;
    return &l2[(offset >> 12) & 0xFFUL];
}

static int memory_page_entry(unsigned long entry) {
    return (entry & 0x2UL) != 0; /* small page descriptor bit1 */
}

static unsigned long page_flags(unsigned char prot) {
    unsigned long flags = OA_L2_TYPE_PAGE | OA_ATTR_CB | OA_ATTR_S | OA_ATTR_NG;
    if (!(prot & OA_PROT_EXEC)) {
        flags |= OA_PAGE_XN;
    }
    if (prot & OA_PROT_WRITE) {
        flags |= OA_ATTR_AP_USER_RW;
    } else {
        flags |= OA_ATTR_AP_RO;
    }
    return flags;
}

static void clear_tables(oa_aspace_impl_t *space) {
    for (unsigned int t = 0; t < OA_USER_L2_TABLES; t++) {
        unsigned long *l2 = l2_table(space, t);
        if (!l2) {
            continue;
        }
        for (int i = 0; i < 256; i++) {
            l2[i] = 0;
        }
    }
    for (unsigned long i = 0; i < OA_PHYS_MAP_TABLES; i++) {
        space->phys_l2[i] = 0;
    }
    memset(space->mmap_bitmap, 0, sizeof(space->mmap_bitmap));
    memset(space->mmap_prot, 0, sizeof(space->mmap_prot));
    memset(space->mmap_shared, 0, sizeof(space->mmap_shared));
}

oa_aspace_t aspace_create(void) {
    int slot = -1;
    for (int i = 0; i < OA_ASPACE_MAX_L1; i++) {
        if (!g_l1_used[i]) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return 0;
    }

    oa_aspace_impl_t *space = g_free_spaces;
    if (space) {
        g_free_spaces = space->next;
        memset(space, 0, 4096);
    } else {
        space = pmm_alloc();
        if (!space) {
            return 0;
        }
        memset(space, 0, 4096);
    }

    void *l2a = pmm_alloc();
    void *l2b = pmm_alloc();
    if (!l2a || !l2b) {
        if (l2a) {
            pmm_free(l2a);
        }
        if (l2b) {
            pmm_free(l2b);
        }
        space->next = g_free_spaces;
        g_free_spaces = space;
        return 0;
    }
    memset(l2a, 0, 4096);
    memset(l2b, 0, 4096);

    unsigned int asid = aspace_alloc_asid();
    if (!asid) {
        pmm_free(l2a);
        pmm_free(l2b);
        space->next = g_free_spaces;
        g_free_spaces = space;
        return 0;
    }

    g_l1_used[slot] = 1;
    unsigned long *l1 = &g_l1_pool[slot][0];
    mmu_fill_kernel_map(l1);
    /* The borrowed-physical window must start unmapped per address space. */
    unsigned long phys_first = OA_PHYS_MAP_BASE >> 20;
    for (unsigned long i = 0; i < OA_PHYS_MAP_TABLES; i++) {
        l1[phys_first + i] = 0;
    }
    for (unsigned int t = 0; t < OA_USER_L2_TABLES; t++) {
        unsigned long *l2 = (t < 4) ? (unsigned long *)l2a
                                    : (unsigned long *)l2b;
        unsigned long table_addr =
            (unsigned long)l2 + (unsigned long)(t % 4) * 1024UL;
        unsigned long base = OA_CODE_VA + (unsigned long)t * 0x100000UL;
        l1[base >> 20] = (table_addr & 0xFFFFFC00UL) | OA_L1_TYPE_TABLE;
    }

    space->used = 1;
    space->asid = asid;
    space->l1_slot = slot;
    space->l1_pa = (unsigned long)l1;
    space->l2_pages[0] = (unsigned long)l2a;
    space->l2_pages[1] = (unsigned long)l2b;
    clear_tables(space);
    space->resident_pages = 1;
    space->code_ro = 0;
    space->next = g_spaces;
    g_spaces = space;
    return (oa_aspace_t)space;
}

oa_aspace_t aspace_clone(oa_aspace_t space) {
    oa_aspace_impl_t *src = (oa_aspace_impl_t *)space;
    if (!src || !src->used) {
        return 0;
    }
    oa_aspace_t handle = aspace_create();
    if (!handle) {
        return 0;
    }
    oa_aspace_impl_t *dst = (oa_aspace_impl_t *)handle;

    for (unsigned int t = 0; t < OA_USER_L2_TABLES; t++) {
        unsigned long *sl2 = l2_table(src, t);
        unsigned long *dl2 = l2_table(dst, t);
        if (!sl2 || !dl2) {
            continue;
        }
        int mmap_table = t >= 6;
        for (unsigned long i = 0; i < 256; i++) {
            unsigned long entry = sl2[i];
            if ((entry & 0x2UL) == 0) {
                continue;
            }
            unsigned long pa = entry & 0xFFFFF000UL;
            unsigned long index = (t - 6) * 256 + i;
            if (mmap_table && src->mmap_shared[index]) {
                dl2[i] = entry;
                continue;
            }
            void *fresh = pmm_alloc();
            if (!fresh) {
                aspace_destroy(handle);
                return 0;
            }
            memcpy(fresh, (void *)pa, 4096);
            dl2[i] = (unsigned long)fresh | (entry & 0xFFFUL);
            dst->resident_pages++;
        }
    }
    memcpy(dst->mmap_bitmap, src->mmap_bitmap, sizeof(src->mmap_bitmap));
    memcpy(dst->mmap_prot, src->mmap_prot, sizeof(src->mmap_prot));
    memcpy(dst->mmap_shared, src->mmap_shared, sizeof(src->mmap_shared));
    dst->code_ro = src->code_ro;

    for (unsigned long table = 0; table < OA_PHYS_MAP_TABLES; table++) {
        if (!src->phys_l2[table]) {
            continue;
        }
        unsigned long *sl2 = (unsigned long *)src->phys_l2[table];
        unsigned long *dl2 = phys_pte(dst,
                                      OA_PHYS_MAP_BASE + table * 0x100000UL,
                                      1);
        if (!dl2) {
            continue;
        }
        unsigned long *base = (unsigned long *)dst->phys_l2[table];
        for (int i = 0; i < 256; i++) {
            base[i] = sl2[i];
        }
        (void)dl2;
    }
    cpu_barrier();
    return handle;
}

int aspace_protect_code(oa_aspace_t space) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return -22;
    }
    for (unsigned int t = 0; t < 2; t++) {
        unsigned long *l2 = l2_table(target, t);
        if (!l2) {
            continue;
        }
        for (int i = 0; i < 256; i++) {
            unsigned long entry = l2[i];
            if ((entry & 0x2UL) == 0) {
                continue;
            }
            unsigned long pa = entry & 0xFFFFF000UL;
            l2[i] = pa | (OA_L2_TYPE_PAGE | OA_ATTR_CB | OA_ATTR_AP_RO |
                          OA_ATTR_S | OA_ATTR_NG);
        }
    }
    target->code_ro = 1;
    aspace_tlb_flush_asid(target->asid);
    cpu_icache_invalidate();
    return 0;
}

int aspace_handle_fault(oa_aspace_t space, unsigned long va) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || target != g_current[aspace_cpu_slot()]) {
        return -22;
    }
    unsigned long *pte = user_pte(target, va);
    if (!pte) {
        return -22;
    }
    unsigned long entry = *pte;
    int table = user_table_index(va);
    if (table >= 0 && table < 2) {
        if (target->code_ro) {
            return -13;
        }
        if (entry & 0x2UL) {
            return -13;
        }
        void *fresh = aspace_alloc_page((unsigned long)target, va, 1);
        if (!fresh) {
            return -12;
        }
        memset(fresh, 0, 4096);
        *pte = (unsigned long)fresh | OA_PAGE_KERNEL_RW;
        target->resident_pages++;
        aspace_tlb_flush_asid(target->asid);
        return 0;
    }
    if (entry & 0x2UL) {
        return -13;
    }
    unsigned long flags;
    if (table >= 6 && table < 8) {
        unsigned long index = (va - OA_MMAP_BASE) / 4096UL;
        if (index >= OA_MMAP_PAGES || !mmap_reserved(target, index)) {
            return -13;
        }
        if ((target->mmap_prot[index] & OA_PROT_READ) == 0) {
            return -13;
        }
        flags = page_flags(target->mmap_prot[index]);
        if (g_fill) {
            unsigned long filled = g_fill(target, va);
            if (filled) {
                *pte = (filled & 0xFFFFF000UL) | flags;
                target->resident_pages++;
                aspace_tlb_flush_asid(target->asid);
                return 0;
            }
        }
    } else {
        flags = OA_PAGE_USER_RW;
    }
    void *fresh = aspace_alloc_page((unsigned long)target, va, 1);
    if (!fresh) {
        return -12;
    }
    memset(fresh, 0, 4096);
    *pte = (unsigned long)fresh | flags;
    target->resident_pages++;
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_protect(oa_aspace_t space, unsigned long va, unsigned long size,
                   unsigned long prot) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || !size) {
        return -22;
    }
    if ((va & 0xFFFUL) || (size & 0xFFFUL)) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va + size > OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    if (!(prot & OA_PROT_READ) ||
        ((prot & (OA_PROT_WRITE | OA_PROT_EXEC)) ==
         (OA_PROT_WRITE | OA_PROT_EXEC))) {
        return -13;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096UL;
        if (!mmap_reserved(target, index)) {
            return -22;
        }
        target->mmap_prot[index] = (unsigned char)prot;
        unsigned long *pte = user_pte(target, va + offset);
        if (pte && (*pte & 0x2UL)) {
            unsigned long pa = *pte & 0xFFFFF000UL;
            *pte = pa | page_flags((unsigned char)prot);
        }
    }
    if ((prot & OA_PROT_EXEC) &&
        target == g_current[aspace_cpu_slot()]) {
        for (unsigned long offset = 0; offset < size; offset += 4096) {
            if (aspace_translate(target, va + offset) != 0) {
                cpu_cache_clean_range(va + offset, va + offset + 4096);
            }
        }
    }
    aspace_tlb_flush_asid(target->asid);
    if (prot & OA_PROT_EXEC) {
        cpu_icache_invalidate();
    }
    return 0;
}

int aspace_mmap_private(oa_aspace_t space, unsigned long va,
                        unsigned long size) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || !size) {
        return -22;
    }
    if ((va & 0xFFFUL) || (size & 0xFFFUL)) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va + size > OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096UL;
        if (!mmap_reserved(target, index)) {
            return -22;
        }
        target->mmap_shared[index] = 0;
    }
    return 0;
}

int aspace_map_page(oa_aspace_t space, unsigned long va,
                    unsigned long pa, unsigned long prot, int shared) {
    (void)space;
    (void)va;
    (void)pa;
    (void)prot;
    (void)shared;
    return -95;
}

unsigned long aspace_mmap_alloc(oa_aspace_t space, unsigned long pages) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || pages == 0 || pages > OA_MMAP_PAGES) {
        return 0;
    }
    for (unsigned long start = 0; start + pages <= OA_MMAP_PAGES; start++) {
        unsigned long i = 0;
        while (i < pages && !mmap_reserved(target, start + i)) {
            i++;
        }
        if (i == pages) {
            for (i = 0; i < pages; i++) {
                mmap_set(target, start + i);
                target->mmap_prot[start + i] = OA_PROT_READ | OA_PROT_WRITE;
                target->mmap_shared[start + i] = 0;
            }
            return OA_MMAP_BASE + start * 4096UL;
        }
    }
    return 0;
}

int aspace_map(oa_aspace_t space, unsigned long va, unsigned long pa,
               unsigned long size, unsigned long flags) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    (void)flags;
    if (!target || !target->used || !pa || !size) {
        return -22;
    }
    if ((va & 0xFFFUL) || (pa & 0xFFFUL) || (size & 0xFFFUL)) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va + size > OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096UL;
        unsigned long *pte = user_pte(target, va + offset);
        if (!pte) {
            return -22;
        }
        unsigned long entry = *pte;
        if ((entry & 0x2UL) && !target->mmap_shared[index]) {
            *pte = 0;
            aspace_tlb_flush_asid(target->asid);
            aspace_release_page(entry & 0xFFFFF000UL);
        }
        int counted = memory_page_entry(entry);
        mmap_set(target, index);
        target->mmap_prot[index] = OA_PROT_READ | OA_PROT_WRITE;
        target->mmap_shared[index] = 0;
        *pte = (pa + offset) | OA_PAGE_USER_RW;
        if (!counted) {
            target->resident_pages++;
        }
    }
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_map_shared(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size, unsigned long prot) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || !pa || !size ||
        (prot & OA_PROT_READ) == 0 || (prot & OA_PROT_EXEC) != 0) {
        return -22;
    }
    if ((va & 0xFFFUL) || (pa & 0xFFFUL) || (size & 0xFFFUL)) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va + size > OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long *pte = user_pte(target, va + offset);
        if (!pte) {
            return -22;
        }
        if (*pte & 0x2UL) {
            return -16;
        }
    }
    unsigned long flags = page_flags((unsigned char)prot);
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096UL;
        unsigned long *pte = user_pte(target, va + offset);
        mmap_set(target, index);
        target->mmap_prot[index] = (unsigned char)prot;
        target->mmap_shared[index] = 1;
        *pte = (pa + offset) | flags;
        target->resident_pages++;
    }
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_map_device(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || !pa || !size) {
        return -22;
    }
    if ((va & 0xFFFUL) || (pa & 0xFFFUL) || (size & 0xFFFUL)) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va + size > OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long *pte = user_pte(target, va + offset);
        if (!pte || (*pte & 0x2UL)) {
            return -16;
        }
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096UL;
        mmap_set(target, index);
        target->mmap_prot[index] = OA_PROT_READ | OA_PROT_WRITE;
        /* Non-zero keeps clone() sharing this PTE and destroy() skipping
         * normal-page release; value 2 marks a device mapping. */
        target->mmap_shared[index] = 2;
        *pte = (pa + offset) | OA_PAGE_DEVICE_USER;
    }
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

static unsigned long aspace_map_phys_flags(oa_aspace_t space,
                                           unsigned long pa,
                                           unsigned long size,
                                           unsigned long attr) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || pa == 0 || size == 0 ||
        (pa & 0xFFFUL) || (size & 0xFFFUL) || size > OA_PHYS_MAP_SIZE) {
        return 0;
    }
    unsigned long pages = size / 4096UL;
    unsigned long run = 0;
    unsigned long start = 0;
    for (unsigned long i = 0; i < OA_PHYS_MAP_PAGES; i++) {
        unsigned long va = OA_PHYS_MAP_BASE + i * 4096UL;
        unsigned long *pte = phys_pte(target, va, 0);
        if (!pte || (*pte & 0x2UL) == 0) {
            if (run == 0) {
                start = i;
            }
            run++;
            if (run == pages) {
                break;
            }
        } else {
            run = 0;
        }
    }
    if (run != pages) {
        return 0;
    }
    unsigned long base = OA_PHYS_MAP_BASE + start * 4096UL;
    unsigned long mapped = 0;
    for (; mapped < pages; mapped++) {
        unsigned long *pte = phys_pte(target, base + mapped * 4096UL, 1);
        if (!pte) {
            break;
        }
        *pte = (pa + mapped * 4096UL) | attr;
    }
    if (mapped != pages) {
        for (unsigned long j = 0; j < mapped; j++) {
            unsigned long *pte = phys_pte(target, base + j * 4096UL, 0);
            if (pte) {
                *pte = 0;
            }
        }
        aspace_tlb_flush_asid(target->asid);
        return 0;
    }
    aspace_tlb_flush_asid(target->asid);
    return base;
}

unsigned long aspace_map_phys(oa_aspace_t space, unsigned long pa,
                              unsigned long size, oa_aspace_map_type_t type) {
    unsigned long attr =
        type == OA_ASPACE_MAP_DEVICE ? OA_PAGE_DEVICE_USER : OA_PAGE_USER_RW;
    return aspace_map_phys_flags(space, pa, size, attr);
}

int aspace_unmap_phys(oa_aspace_t space, unsigned long va, unsigned long size) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || size == 0 || (va & 0xFFFUL) ||
        (size & 0xFFFUL) || va < OA_PHYS_MAP_BASE ||
        va + size < va || va + size > OA_PHYS_MAP_BASE + OA_PHYS_MAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long *pte = phys_pte(target, va + offset, 0);
        if (pte) {
            *pte = 0;
        }
    }
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || !size) {
        return -22;
    }
    if ((va & 0xFFFUL) || (size & 0xFFFUL)) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va + size > OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096UL;
        unsigned long *pte = user_pte(target, va + offset);
        if (pte && (*pte & 0x2UL)) {
            unsigned long old = *pte & 0xFFFFF000UL;
            int shared = target->mmap_shared[index];
            if (target->resident_pages > 0) {
                target->resident_pages--;
            }
            *pte = 0;
            aspace_tlb_flush_asid(target->asid);
            if (!shared) {
                aspace_release_page(old);
            }
        }
        mmap_clear(target, index);
        target->mmap_prot[index] = 0;
        target->mmap_shared[index] = 0;
    }
    return 0;
}

int aspace_unmap_page(oa_aspace_t space, unsigned long va) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return -22;
    }
    unsigned long *pte = user_pte(target, va);
    if (!pte) {
        return 0;
    }
    if ((*pte & 0x2UL) != 0) {
        int table = user_table_index(va);
        if (table >= 6 && table < 8) {
            unsigned long index = (va - OA_MMAP_BASE) / 4096UL;
            if (target->mmap_shared[index]) {
                return 0;
            }
        }
        if (target->resident_pages > 0) {
            target->resident_pages--;
        }
        *pte = 0;
        aspace_tlb_flush_asid(target->asid);
    }
    return 0;
}

unsigned long aspace_translate(oa_aspace_t space, unsigned long va) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return 0;
    }
    unsigned long *l1 = l1_table(target);
    unsigned long index = va >> 20;
    if (index >= 4096) {
        return 0;
    }
    unsigned long entry = l1[index];
    unsigned long type = entry & 0x3UL;
    if (type == OA_L1_TYPE_SECTION) {
        return (entry & 0xFFF00000UL) | (va & 0xFFFFFUL);
    }
    if (type == OA_L1_TYPE_TABLE) {
        unsigned long *l2 = (unsigned long *)(entry & 0xFFFFFC00UL);
        unsigned long l2_entry = l2[(va >> 12) & 0xFFUL];
        if ((l2_entry & 0x2UL) == 0) {
            return 0;
        }
        return (l2_entry & 0xFFFFF000UL) | (va & 0xFFFUL);
    }
    return 0;
}

unsigned long aspace_memory_bytes(oa_aspace_t space) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return 0;
    }
    return target->resident_pages * 4096UL;
}

int aspace_switch(oa_aspace_t space) {
    oa_aspace_impl_t *next = (oa_aspace_impl_t *)space;
    if (!next || !next->used) {
        return -22;
    }
    unsigned int slot = aspace_cpu_slot();
    oa_aspace_impl_t *prev = g_current[slot];
    if (prev && prev->asid) {
        g_asid_cpus[prev->asid] |= (unsigned char)(1u << slot);
    }
    if (next->asid) {
        g_asid_cpus[next->asid] |= (unsigned char)(1u << slot);
    }
    unsigned long zero = 0;
    /* Switch TTBR0 + per-process ASID without flushing global TLB entries.
     * Old user entries remain tagged with their old ASID and are reclaimed
     * by ASID shootdown on destroy/unmap. */
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 2" :: "r"(zero) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 0"
                     :: "r"(next->l1_pa | OA_MMU_TTB_FLAGS_SMP) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c13, c0, 1"
                     :: "r"(next->asid) : "memory");
    __asm__ volatile("mcr p15, 0, %0, c3, c0, 0" :: "r"(1UL) : "memory");
    cpu_barrier();
    g_current[slot] = next;
    return 0;
}

int aspace_destroy(oa_aspace_t space) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return -22;
    }
    for (unsigned int cpu = 0; cpu < OA_ASPACE_CPUS; cpu++) {
        if (target == g_current[cpu]) {
            return -22;
        }
    }
    aspace_tlb_flush_asid(target->asid);
    aspace_free_asid(target->asid);
    target->asid = 0;
    for (unsigned int t = 0; t < OA_USER_L2_TABLES; t++) {
        unsigned long *l2 = l2_table(target, t);
        if (!l2) {
            continue;
        }
        int mmap_table = t >= 6;
        for (unsigned long i = 0; i < 256; i++) {
            unsigned long entry = l2[i];
            if ((entry & 0x2UL) == 0) {
                continue;
            }
            if (mmap_table) {
                unsigned long index = (t - 6) * 256 + i;
                if (target->mmap_shared[index]) {
                    continue;
                }
            }
            aspace_release_page(entry & 0xFFFFF000UL);
        }
    }
    for (unsigned long i = 0; i < OA_PHYS_MAP_TABLES; i++) {
        if (target->phys_l2[i]) {
            pmm_free((void *)target->phys_l2[i]);
        }
    }
    if (target->l1_slot >= 0 && target->l1_slot < OA_ASPACE_MAX_L1) {
        g_l1_used[target->l1_slot] = 0;
    }
    if (target->l2_pages[0]) {
        pmm_free((void *)target->l2_pages[0]);
    }
    if (target->l2_pages[1]) {
        pmm_free((void *)target->l2_pages[1]);
    }
    oa_aspace_impl_t **link = &g_spaces;
    while (*link && *link != target) {
        link = &(*link)->next;
    }
    if (*link == target) {
        *link = target->next;
    }
    target->resident_pages = 0;
    target->used = 0;
    target->next = g_free_spaces;
    g_free_spaces = target;
    return 0;
}

oa_aspace_t aspace_current(void) {
    return (oa_aspace_t)g_current[aspace_cpu_slot()];
}

void aspace_set_fill(oa_aspace_fill_t fn) {
    g_fill = fn;
}

void aspace_set_tlb_hook(oa_aspace_tlb_hook_t fn) {
    g_tlb_hook = fn;
}
