/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "aspace.h"
#include "kernel.h"
#include "pmm.h"
#include "cpu.h"
#include "string.h"

#define OA_ASPACE_CPUS 4
#define OA_REGION_SIZE OA_USER_REGION_SIZE

#define OA_BLOCK_KERNEL 0x705UL
#define OA_NG (1UL << 11)
#define OA_PAGE_USER (0x747UL | OA_NG)
#define OA_PAGE_USER_RO (0x7C7UL | OA_NG)
#define OA_PAGE_KERNEL_RW (0x707UL | OA_NG)
#define OA_PAGE_DEVICE_USER (0x743UL | OA_NG)
#define OA_PAGE_NC_USER (0x74BUL | OA_NG)
#define OA_PAGE_NC_USER_RO (0x7CBUL | OA_NG)
#define OA_UXN (1UL << 54)
#define OA_PXN (1UL << 53)

#define OA_CODE_VA OA_USER_CODE_BASE
#define OA_STACK_VA OA_USER_STACK_BASE
#define OA_DATA_VA OA_USER_DATA_BASE
#define OA_MMAP_BASE OA_USER_MMAP_BASE
#define OA_MMAP_SIZE OA_USER_MMAP_SIZE
#define OA_MMAP_PAGES (OA_MMAP_SIZE / 4096UL)
#define OA_MMAP_L3_PAGES ((OA_MMAP_SIZE + OA_REGION_SIZE - 1UL) / OA_REGION_SIZE)
/* The AArch64 mmap window is one contiguous demand-paged arena.  SHM and
 * service mappings are allocated dynamically inside it (or explicitly mapped
 * into free pages) and reserve their pages in mmap_bitmap; there are no
 * fixed VA holes carved out of the arena. */
#define OA_MMAP_L3_ENTRIES 512UL
#define OA_PHYS_MAP_BASE OA_USER_PHYS_BASE
#define OA_PHYS_MAP_SIZE OA_USER_PHYS_SIZE
#define OA_PHYS_MAP_PAGES (OA_PHYS_MAP_SIZE / 4096UL)
#define OA_PHYS_MAP_L2_ENTRIES (OA_PHYS_MAP_SIZE / OA_REGION_SIZE)
#define OA_PHYS_MAP_L1_INDEX ((OA_PHYS_MAP_BASE >> 30) & 511UL)
#define OA_EXT_CODE_BASE OA_USER_EXT_CODE_BASE
#define OA_EXT_CODE_SIZE OA_USER_EXT_CODE_SIZE
#define OA_EXT_CODE_L2_FIRST ((OA_EXT_CODE_BASE >> 21) & 511UL)
#define OA_EXT_CODE_L2_COUNT (OA_EXT_CODE_SIZE / OA_REGION_SIZE)
#define OA_EXT_DATA_BASE OA_USER_EXT_DATA_BASE
#define OA_EXT_DATA_SIZE OA_USER_EXT_DATA_SIZE
#define OA_EXT_DATA_L2_FIRST ((OA_EXT_DATA_BASE >> 21) & 511UL)
#define OA_EXT_DATA_L2_COUNT (OA_EXT_DATA_SIZE / OA_REGION_SIZE)
#define OA_COW_STACK 0x1U
#define OA_COW_DATA 0x2U
#define OA_MMAP_SHARED 0x1U
#define OA_MMAP_DEVICE 0x2U
#define OA_MMAP_OWNED 0x4U
#define OA_MMIO_BLOCK_FLAGS (0x401UL | OA_UXN | OA_PXN)
#define OA_BUFFER_BLOCK_FLAGS (0x709UL | OA_UXN | OA_PXN)
#define OA_SPLIT_L2_MAX 8

typedef struct oa_aspace_impl {
    int used;
    unsigned int asid;
    unsigned long l1_pa;
    unsigned long l2_pa;
    unsigned long split_l2_pa[OA_SPLIT_L2_MAX];
    unsigned int split_l2_count;
    unsigned long code_l3_pa;
    unsigned long stack_l3_pa;
    unsigned long data_l3_pa;
    unsigned long mmap_l3_pa[OA_MMAP_L3_PAGES];
    unsigned long phys_l2_pa;
    unsigned char mmap_bitmap[OA_MMAP_PAGES / 8];
    unsigned char mmap_prot[OA_MMAP_PAGES];
    unsigned char mmap_shared[OA_MMAP_PAGES];
    unsigned long resident_pages;
    unsigned int code_ro;
    unsigned int cow;
    unsigned int mmap_cow;
    struct oa_aspace_impl *next;
} oa_aspace_impl_t;

#define OA_ASPACE_META_PAGES ((sizeof(oa_aspace_impl_t) + 4095UL) / 4096UL)

static oa_aspace_impl_t *g_spaces;
static oa_aspace_impl_t *g_free_spaces;
static oa_aspace_impl_t *g_current[OA_ASPACE_CPUS];
static oa_aspace_fill_t g_fill;
static oa_aspace_tlb_hook_t g_tlb_hook;
static unsigned char g_asid_used[256];
static unsigned char g_asid_cpus[256];
static const oa_mem_region_t *g_platform_regions;
static unsigned long g_platform_region_count;

void aspace_set_platform_map(const struct oa_mem_map *map) {
    if (map && map->regions) {
        g_platform_regions = map->regions;
        g_platform_region_count = map->count;
    } else {
        g_platform_regions = 0;
        g_platform_region_count = 0;
    }
}

/* Override platform MMIO/buffer ranges in a freshly built kernel identity
 * map.  A 1 GiB block with conflicting attributes is split into 2 MiB
 * entries in a private L2 table; already-matching blocks are left untouched. */
static void aspace_apply_platform_mmio(oa_aspace_impl_t *space,
                                       unsigned long *l1p) {
    if (!g_platform_regions) {
        return;
    }
    for (unsigned long r = 0; r < g_platform_region_count; r++) {
        const oa_mem_region_t *region = &g_platform_regions[r];
        unsigned long target_flags;
        if (region->type == OA_MEM_MMIO) {
            target_flags = OA_MMIO_BLOCK_FLAGS;
        } else if (region->type == OA_MEM_BUFFER) {
            target_flags = OA_BUFFER_BLOCK_FLAGS;
        } else {
            continue;
        }
        if (region->size == 0 ||
            region->base + region->size < region->base) {
            continue;
        }
        unsigned long start = region->base & ~(OA_REGION_SIZE - 1UL);
        unsigned long end = region->base + region->size;
        end = (end + OA_REGION_SIZE - 1UL) & ~(OA_REGION_SIZE - 1UL);
        for (unsigned long addr = start; addr < end;
             addr += OA_REGION_SIZE) {
            unsigned int l1_index = (unsigned int)((addr >> 30) & 511UL);
            unsigned long entry = l1p[l1_index];
            unsigned long *table = 0;
            if ((entry & 3UL) == 0) {
                if (space->split_l2_count >= OA_SPLIT_L2_MAX) {
                    continue;
                }
                table = pmm_alloc();
                if (!table) {
                    continue;
                }
                memset(table, 0, 4096);
                space->split_l2_pa[space->split_l2_count++] =
                    (unsigned long)table;
                l1p[l1_index] = (unsigned long)table | 3UL;
            } else if ((entry & 3UL) == 3UL) {
                table = (unsigned long *)(entry & ~0xFFFUL);
            } else {
                unsigned long attrs = (entry & 0xFFFUL) |
                                      (entry & (OA_UXN | OA_PXN));
                if (attrs == target_flags) {
                    continue;
                }
                if (space->split_l2_count >= OA_SPLIT_L2_MAX) {
                    continue;
                }
                table = pmm_alloc();
                if (!table) {
                    continue;
                }
                unsigned long base = (unsigned long)l1_index * 0x40000000UL;
                for (int i = 0; i < 512; i++) {
                    table[i] = (base + (unsigned long)i * OA_REGION_SIZE) |
                               attrs;
                }
                space->split_l2_pa[space->split_l2_count++] =
                    (unsigned long)table;
                l1p[l1_index] = (unsigned long)table | 3UL;
            }
            table[(addr >> 21) & 511UL] = addr | target_flags;
        }
    }
}

extern char _start[];

extern void *oa_paging_alloc(unsigned long owner, unsigned long va, int write)
    __attribute__((weak));
extern int oa_paging_owns(const void *page) __attribute__((weak));
extern void oa_paging_release(void *page) __attribute__((weak));

static int is_ext_va(unsigned long va) {
    return (va >= OA_EXT_CODE_BASE && va < OA_EXT_CODE_BASE + OA_EXT_CODE_SIZE) ||
           (va >= OA_EXT_DATA_BASE && va < OA_EXT_DATA_BASE + OA_EXT_DATA_SIZE);
}

static void *aspace_alloc_page(unsigned long owner, unsigned long va, int write) {
    /* Extended runtime regions are backed directly by the PMM so large
     * runtimes cannot exhaust the small legacy paging pool. */
    if (!is_ext_va(va) && oa_paging_alloc) {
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

/* Targeted TLB shootdown: invalidate one address space by ASID.  The
 * instruction is inner-shareable, so all CPUs drop stale entries for this
 * ASID without flushing unrelated address spaces. */
static void aspace_tlb_flush_asid(unsigned int asid) {
    if (asid == 0) {
        __asm__ volatile("dsb ishst\ntlbi vmalle1is" ::: "memory");
        cpu_barrier();
        return;
    }
    __asm__ volatile("dsb ishst" ::: "memory");
    unsigned int self = aspace_cpu_slot();
    unsigned int remote = 0;
    for (unsigned int cpu = 0; cpu < OA_ASPACE_CPUS; cpu++) {
        if (cpu != self && (g_asid_cpus[asid] & (1u << cpu)) != 0) {
            remote |= 1u << cpu;
        }
    }
    if (g_tlb_hook && remote != 0) {
        g_tlb_hook(asid, remote);
    }
    unsigned long value = (unsigned long)asid << 48;
    if (g_tlb_hook) {
        __asm__ volatile("tlbi aside1, %0" :: "r"(value) : "memory");
    } else {
        __asm__ volatile("tlbi aside1is, %0" :: "r"(value) : "memory");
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

static unsigned long *mmap_pte(oa_aspace_impl_t *space, unsigned long index) {
    if (!space || index >= OA_MMAP_PAGES) {
        return 0;
    }
    unsigned long table = index / OA_MMAP_L3_ENTRIES;
    if (table >= OA_MMAP_L3_PAGES || !space->mmap_l3_pa[table]) {
        return 0;
    }
    return (unsigned long *)space->mmap_l3_pa[table] +
           (index % OA_MMAP_L3_ENTRIES);
}

static unsigned long *phys_l2_table(oa_aspace_impl_t *space) {
    if (!space || !space->phys_l2_pa) {
        return 0;
    }
    return (unsigned long *)space->phys_l2_pa;
}

static unsigned long *region_l3_table(oa_aspace_impl_t *space,
                                      unsigned long l2_index, int create) {
    if (!space || !space->used || l2_index >= 512) {
        return 0;
    }
    unsigned long *l2 = (unsigned long *)space->l2_pa;
    if (!l2) {
        return 0;
    }
    if ((l2[l2_index] & 3UL) != 3UL) {
        if (!create || l2[l2_index] != 0) {
            return 0;
        }
        unsigned long *l3 = pmm_alloc();
        if (!l3) {
            return 0;
        }
        memset(l3, 0, 4096);
        l2[l2_index] = (unsigned long)l3 | 3UL;
    }
    return (unsigned long *)(l2[l2_index] & ~0xFFFUL);
}

static unsigned long *ext_pte(oa_aspace_impl_t *space, unsigned long va,
                              int create) {
    unsigned long l2_index = (va >> 21) & 511UL;
    unsigned long *l3 = region_l3_table(space, l2_index, create);
    if (!l3) {
        return 0;
    }
    return &l3[(va & (OA_REGION_SIZE - 1)) / 4096UL];
}

static unsigned long *phys_pte(oa_aspace_impl_t *space, unsigned long va,
                               int create) {
    if (!space || !space->used || va < OA_PHYS_MAP_BASE ||
        va >= OA_PHYS_MAP_BASE + OA_PHYS_MAP_SIZE) {
        return 0;
    }
    unsigned long offset = va - OA_PHYS_MAP_BASE;
    unsigned long l2_index = offset / OA_REGION_SIZE;
    unsigned long *l2 = phys_l2_table(space);
    if (!l2 || l2_index >= OA_PHYS_MAP_L2_ENTRIES) {
        return 0;
    }
    if ((l2[l2_index] & 3UL) != 3UL) {
        if (!create) {
            return 0;
        }
        unsigned long *l3 = pmm_alloc();
        if (!l3) {
            return 0;
        }
        memset(l3, 0, 4096);
        l2[l2_index] = (unsigned long)l3 | 3UL;
    }
    unsigned long *l3 = (unsigned long *)(l2[l2_index] & ~0xFFFUL);
    unsigned long l3_index = (offset % OA_REGION_SIZE) / 4096UL;
    return &l3[l3_index];
}

static int phys_pte_mapped(oa_aspace_impl_t *space, unsigned long va) {
    unsigned long *pte = phys_pte(space, va, 0);
    return pte && (*pte & 1UL) != 0;
}

static unsigned long page_flags(unsigned char prot) {
    unsigned long flags;
    if (prot == 0) {
        flags = OA_PAGE_KERNEL_RW;
    } else {
        flags = (prot & OA_PROT_WRITE) ? OA_PAGE_USER : OA_PAGE_USER_RO;
    }
    if (!(prot & OA_PROT_EXEC)) {
        flags |= OA_UXN | OA_PXN;
    }
    return flags;
}

static int memory_page_entry(unsigned long entry) {
    return (entry & 1UL) != 0 && (entry & (7UL << 2)) != 0;
}

static unsigned long count_l3_table(unsigned long *l3) {
    unsigned long pages = 0;
    if (!l3) {
        return 0;
    }
    for (int i = 0; i < 512; i++) {
        if (memory_page_entry(l3[i])) {
            pages++;
        }
    }
    return pages;
}

static unsigned long count_ext_region(const oa_aspace_impl_t *target,
                                      unsigned long first, unsigned long count) {
    unsigned long pages = 0;
    for (unsigned long l2i = first; l2i < first + count; l2i++) {
        unsigned long *l3 =
            region_l3_table((oa_aspace_impl_t *)target, l2i, 0);
        pages += count_l3_table(l3);
    }
    return pages;
}

static unsigned long aspace_count_resident(const oa_aspace_impl_t *target) {
    unsigned long pages = 0;
    unsigned long *tables[3] = {
        (unsigned long *)target->code_l3_pa,
        (unsigned long *)target->stack_l3_pa,
        (unsigned long *)target->data_l3_pa,
    };
    for (int t = 0; t < 3; t++) {
        pages += count_l3_table(tables[t]);
    }
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        pages += count_l3_table((unsigned long *)target->mmap_l3_pa[t]);
    }
    pages += count_ext_region(target, OA_EXT_CODE_L2_FIRST,
                              OA_EXT_CODE_L2_COUNT);
    pages += count_ext_region(target, OA_EXT_DATA_L2_FIRST,
                              OA_EXT_DATA_L2_COUNT);
    return pages;
}

static void share_region(unsigned long *src, unsigned long *dst,
                         unsigned long flags) {
    for (int i = 0; i < 512; i++) {
        unsigned long entry = src[i];
        if ((entry & 1UL) == 0) {
            dst[i] = 0;
            continue;
        }
        unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
        pmm_retain_page(pa);
        src[i] = pa | flags;
        dst[i] = src[i];
    }
}

static void copy_phys_map(oa_aspace_impl_t *src, oa_aspace_impl_t *dst) {
    unsigned long *src_l2 = phys_l2_table(src);
    unsigned long *dst_l2 = phys_l2_table(dst);
    if (!src_l2 || !dst_l2) {
        return;
    }
    for (unsigned long i = 0; i < OA_PHYS_MAP_L2_ENTRIES; i++) {
        if ((src_l2[i] & 3UL) != 3UL) {
            continue;
        }
        void *page = pmm_alloc();
        if (!page) {
            continue;
        }
        memset(page, 0, 4096);
        unsigned long *src_l3 = (unsigned long *)(src_l2[i] & ~0xFFFUL);
        unsigned long *dst_l3 = (unsigned long *)page;
        for (int j = 0; j < 512; j++) {
            if ((src_l3[j] & 1UL) != 0) {
                dst_l3[j] = src_l3[j];
            }
        }
        dst_l2[i] = (unsigned long)dst_l3 | 3UL;
    }
}

static void clone_ext_region(oa_aspace_impl_t *src, oa_aspace_impl_t *dst,
                             unsigned long first, unsigned long count,
                             int code) {
    for (unsigned long l2i = first; l2i < first + count; l2i++) {
        unsigned long *src_l3 = region_l3_table(src, l2i, 0);
        if (!src_l3) {
            continue;
        }
        int any = 0;
        for (int i = 0; i < 512; i++) {
            if ((src_l3[i] & 1UL) != 0) {
                any = 1;
                break;
            }
        }
        if (!any) {
            continue;
        }
        unsigned long *dst_l3 = region_l3_table(dst, l2i, 1);
        if (!dst_l3) {
            continue;
        }
        unsigned long flags =
            code ? OA_PAGE_USER_RO
                 : (OA_PAGE_USER_RO | OA_UXN | OA_PXN | (1UL << 7));
        for (int i = 0; i < 512; i++) {
            unsigned long entry = src_l3[i];
            if ((entry & 1UL) == 0) {
                continue;
            }
            unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
            pmm_retain_page(pa);
            src_l3[i] = pa | flags;
            dst_l3[i] = src_l3[i];
        }
    }
}

oa_aspace_t aspace_create(void) {
    oa_aspace_impl_t *space = g_free_spaces;
    if (space) {
        g_free_spaces = space->next;
        memset(space, 0, sizeof(*space));
    } else {
        space = pmm_alloc_contiguous(OA_ASPACE_META_PAGES);
        if (!space) {
            return 0;
        }
        memset(space, 0, sizeof(*space));
    }

    unsigned int asid = aspace_alloc_asid();
    if (!asid) {
        space->next = g_free_spaces;
        g_free_spaces = space;
        return 0;
    }

    void *l1 = pmm_alloc();
    void *l2 = pmm_alloc();
    void *code = pmm_alloc();
    void *stack = pmm_alloc();
    void *data = pmm_alloc();
    void *mmap[OA_MMAP_L3_PAGES];
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        mmap[t] = pmm_alloc();
    }
    void *phys_l2 = pmm_alloc();
    void *tramp = pmm_alloc();
    int mmap_ok = 1;
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        if (!mmap[t]) {
            mmap_ok = 0;
        }
    }
    if (!l1 || !l2 || !code || !stack || !data || !mmap_ok || !phys_l2 ||
        !tramp) {
        if (l1) {
            pmm_free(l1);
        }
        if (l2) {
            pmm_free(l2);
        }
        if (code) {
            pmm_free(code);
        }
        if (stack) {
            pmm_free(stack);
        }
        if (data) {
            pmm_free(data);
        }
        for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
            if (mmap[t]) {
                pmm_free(mmap[t]);
            }
        }
        if (phys_l2) {
            pmm_free(phys_l2);
        }
        if (tramp) {
            pmm_free(tramp);
        }
        aspace_free_asid(asid);
        space->next = g_free_spaces;
        g_free_spaces = space;
        return 0;
    }

    unsigned long *l1p = (unsigned long *)l1;
    unsigned long *l2p = (unsigned long *)l2;
    memset(l1p, 0, 4096);
    memset(l2p, 0, 4096);
    memset(code, 0, 4096);
    memset(stack, 0, 4096);
    memset(data, 0, 4096);
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        memset(mmap[t], 0, 4096);
    }
    memset(phys_l2, 0, 4096);

    for (int i = 0; i < 64; i++) {
        l2p[i] = (0x40000000UL + (unsigned long)i * OA_REGION_SIZE)
                 | OA_BLOCK_KERNEL | OA_UXN;
    }
    l2p[64] = (unsigned long)code | 0x3UL;  /* per-process code pages */
    l2p[65] = (unsigned long)stack | 0x3UL; /* demand-paged stack */
    l2p[66] = (unsigned long)data | 0x3UL;  /* demand-paged data */
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        l2p[67 + t] = (unsigned long)mmap[t] | 0x3UL;
    }
    for (int i = 67 + (int)OA_MMAP_L3_PAGES; i < 512; i++) {
        /* Extended code/data L2 slots stay empty and gain L3 tables on
         * demand; never cover them with kernel block descriptors. */
        if ((unsigned long)i >= OA_EXT_CODE_L2_FIRST &&
            (unsigned long)i < OA_EXT_DATA_L2_FIRST + OA_EXT_DATA_L2_COUNT) {
            continue;
        }
        l2p[i] = (0x40000000UL + (unsigned long)i * OA_REGION_SIZE)
                 | OA_BLOCK_KERNEL | OA_UXN;
    }

    unsigned int *tramp_code = (unsigned int *)tramp;
    tramp_code[0] = 0xD2800640; /* movz x0, #OA_SIGNAL_SIGRETURN */
    tramp_code[1] = 0xD4000001; /* svc #0 */
    tramp_code[2] = 0x14000000; /* b . */
    tramp_code[3] = 0xD503201F; /* nop */
    unsigned long *code_l3 = (unsigned long *)code;
    unsigned long tramp_index = (OA_SIGNAL_TRAMPOLINE_VA - OA_CODE_VA) / 4096;
    code_l3[tramp_index] = (unsigned long)tramp | OA_PAGE_USER_RO;

    /* QEMU virt links the kernel at 0x40000000 and needs the low 1 GiB as
     * Device for virtio/mmio; Pi5 links the kernel at 0x80000, where it must
     * stay Normal cacheable (atomics and instruction fetch require it). */
    if ((unsigned long)_start < 0x40000000UL) {
        l1p[0] = 0x00000000UL | OA_BLOCK_KERNEL | OA_UXN;
    } else {
        l1p[0] = 0x00000000UL | 0x401UL;
    }
    l1p[1] = (unsigned long)l2 | 0x3UL;
    l1p[2] = 0x80000000UL | OA_BLOCK_KERNEL;
    /* SC8280XP links the kernel at 0xF1000000 (0xC0000000-0xFFFFFFFF L1
     * slot).  Map that 1 GiB block Normal in every process page table so the
     * kernel image and low-RAM PMM pages stay executable/accessible after
     * switching TTBR0 to an EL0 address space. */
    if ((unsigned long)_start >= 0xC0000000UL) {
        l1p[3] = 0xC0000000UL | OA_BLOCK_KERNEL;
    }
    l1p[OA_PHYS_MAP_L1_INDEX] = (unsigned long)phys_l2 | 0x3UL;
    /* BCM2712 64 GiB peripheral window and the RP1 0x1f00000000 window. */
    for (int i = 0; i < 4; i++) {
        l1p[64 + i] = (0x1000000000UL + (unsigned long)i * 0x40000000UL)
                      | 0x401UL | OA_UXN | OA_PXN;
    }
    l1p[124] = 0x1F00000000UL | 0x401UL | OA_UXN | OA_PXN;

    space->used = 1;
    space->asid = asid;
    space->l1_pa = (unsigned long)l1;
    space->l2_pa = (unsigned long)l2;
    aspace_apply_platform_mmio(space, l1p);
    space->code_l3_pa = (unsigned long)code;
    space->stack_l3_pa = (unsigned long)stack;
    space->data_l3_pa = (unsigned long)data;
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        space->mmap_l3_pa[t] = (unsigned long)mmap[t];
    }
    space->phys_l2_pa = (unsigned long)phys_l2;
    memset(space->mmap_bitmap, 0, sizeof(space->mmap_bitmap));
    memset(space->mmap_prot, 0, sizeof(space->mmap_prot));
    memset(space->mmap_shared, 0, sizeof(space->mmap_shared));
    space->resident_pages = 1;
    space->code_ro = 0;
    space->cow = 0;
    space->mmap_cow = 0;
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

    share_region((unsigned long *)src->code_l3_pa,
                 (unsigned long *)dst->code_l3_pa,
                 OA_PAGE_USER_RO);
    share_region((unsigned long *)src->stack_l3_pa,
                 (unsigned long *)dst->stack_l3_pa,
                 OA_PAGE_USER_RO | OA_UXN | OA_PXN);
    share_region((unsigned long *)src->data_l3_pa,
                 (unsigned long *)dst->data_l3_pa,
                 OA_PAGE_USER_RO | OA_UXN | OA_PXN);
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        unsigned long *src_mmap = (unsigned long *)src->mmap_l3_pa[t];
        unsigned long *dst_mmap = (unsigned long *)dst->mmap_l3_pa[t];
        for (unsigned long i = 0; i < OA_MMAP_L3_ENTRIES; i++) {
            unsigned long index = t * OA_MMAP_L3_ENTRIES + i;
            unsigned long entry = src_mmap[i];
            if ((entry & 1UL) == 0) {
                dst_mmap[i] = 0;
                continue;
            }
            unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
            unsigned char kind = src->mmap_shared[index];
            if (kind & OA_MMAP_DEVICE) {
                /* MMIO stays Device memory in both processes; it must never
                 * be marked read-only/COW or copied through normal memory. */
                src_mmap[i] = entry;
                dst_mmap[i] = entry;
                dst->mmap_shared[index] = OA_MMAP_DEVICE;
                continue;
            }
            if (kind & OA_MMAP_SHARED) {
                unsigned long flags = page_flags(src->mmap_prot[index]);
                if (kind & OA_MMAP_OWNED) {
                    pmm_retain_page(pa);
                }
                src_mmap[i] = pa | flags;
                dst_mmap[i] = src_mmap[i];
                dst->mmap_shared[index] = kind;
                continue;
            }
            pmm_retain_page(pa);
            unsigned long flags =
                page_flags(src->mmap_prot[index]) | (1UL << 7);
            src_mmap[i] = pa | flags;
            dst_mmap[i] = src_mmap[i];
        }
    }
    memcpy(dst->mmap_bitmap, src->mmap_bitmap, sizeof(src->mmap_bitmap));
    memcpy(dst->mmap_prot, src->mmap_prot, sizeof(src->mmap_prot));
    memcpy(dst->mmap_shared, src->mmap_shared, sizeof(src->mmap_shared));
    copy_phys_map(src, dst);
    clone_ext_region(src, dst, OA_EXT_CODE_L2_FIRST,
                     OA_EXT_CODE_L2_COUNT, 1);
    clone_ext_region(src, dst, OA_EXT_DATA_L2_FIRST,
                     OA_EXT_DATA_L2_COUNT, 0);

    dst->resident_pages = aspace_count_resident(dst);
    src->code_ro = 1;
    dst->code_ro = 1;
    src->cow |= OA_COW_STACK | OA_COW_DATA;
    dst->cow = OA_COW_STACK | OA_COW_DATA;
    src->mmap_cow = 1;
    dst->mmap_cow = 1;

    aspace_tlb_flush_asid(src->asid);
    return handle;
}

static void protect_l3_table(unsigned long *l3) {
    if (!l3) {
        return;
    }
    for (int i = 0; i < 512; i++) {
        unsigned long entry = l3[i];
        if ((entry & 1UL) == 0) {
            continue;
        }
        unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
        l3[i] = pa | OA_PAGE_USER_RO;
    }
}

int aspace_protect_code(oa_aspace_t space) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return -22;
    }
    protect_l3_table((unsigned long *)target->code_l3_pa);
    for (unsigned long l2i = OA_EXT_CODE_L2_FIRST;
         l2i < OA_EXT_CODE_L2_FIRST + OA_EXT_CODE_L2_COUNT; l2i++) {
        protect_l3_table(region_l3_table(target, l2i, 0));
    }
    target->code_ro = 1;
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_handle_fault(oa_aspace_t space, unsigned long va) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || target != g_current[aspace_cpu_slot()]) {
        return -22;
    }
    if (va >= OA_CODE_VA && va < OA_CODE_VA + OA_REGION_SIZE) {
        if (target->code_ro) {
            return -13;
        }
        unsigned long *l3 = (unsigned long *)target->code_l3_pa;
        unsigned long page_index = (va - OA_CODE_VA) / 4096;
        if ((l3[page_index] & 1UL) != 0) {
            return -13;
        }
        void *fresh = aspace_alloc_page((unsigned long)target, va, 1);
        if (!fresh) {
            return -12;
        }
        memset(fresh, 0, 4096);
        l3[page_index] = (unsigned long)fresh
                       | OA_PAGE_KERNEL_RW | OA_UXN | OA_PXN;
        target->resident_pages++;
        aspace_tlb_flush_asid(target->asid);
        return 0;
    }
    if (va >= OA_EXT_CODE_BASE && va < OA_EXT_CODE_BASE + OA_EXT_CODE_SIZE) {
        if (target->code_ro) {
            return -13;
        }
        unsigned long *pte = ext_pte(target, va, 1);
        if (!pte) {
            return -12;
        }
        if ((*pte & 1UL) != 0) {
            return -13;
        }
        void *fresh = pmm_alloc();
        if (!fresh) {
            return -12;
        }
        memset(fresh, 0, 4096);
        *pte = (unsigned long)fresh | OA_PAGE_KERNEL_RW | OA_UXN | OA_PXN;
        target->resident_pages++;
        aspace_tlb_flush_asid(target->asid);
        return 0;
    }

    unsigned long *l3;
    unsigned long *pte;
    unsigned int cow_bit;
    unsigned long page_index;
    if (va >= OA_STACK_VA && va < OA_STACK_VA + OA_REGION_SIZE) {
        l3 = (unsigned long *)target->stack_l3_pa;
        cow_bit = OA_COW_STACK;
        page_index = (va - OA_STACK_VA) / 4096;
        pte = &l3[page_index];
    } else if (va >= OA_DATA_VA && va < OA_DATA_VA + OA_REGION_SIZE) {
        l3 = (unsigned long *)target->data_l3_pa;
        cow_bit = OA_COW_DATA;
        page_index = (va - OA_DATA_VA) / 4096;
        pte = &l3[page_index];
    } else if (va >= OA_EXT_DATA_BASE &&
               va < OA_EXT_DATA_BASE + OA_EXT_DATA_SIZE) {
        cow_bit = OA_COW_DATA;
        page_index = 0;
        pte = ext_pte(target, va, 1);
        if (!pte) {
            return -12;
        }
    } else if (va >= OA_MMAP_BASE && va < OA_MMAP_BASE + OA_MMAP_SIZE) {
        cow_bit = 0;
        page_index = (va - OA_MMAP_BASE) / 4096;
        pte = mmap_pte(target, page_index);
        if (!pte) {
            return -13;
        }
        if (!mmap_reserved(target, page_index) ||
            (target->mmap_shared[page_index] & OA_MMAP_DEVICE)) {
            return -13;
        }
    } else {
        return -22;
    }

    unsigned long map_flags = OA_PAGE_USER | OA_UXN | OA_PXN;
    if (cow_bit == 0) {
        map_flags = page_flags(target->mmap_prot[page_index]);
    }

    unsigned long entry = *pte;
    if ((entry & 1UL) == 0) {
        if (cow_bit == 0 && g_fill) {
            unsigned long filled = g_fill(target, va);
            if (filled) {
                *pte = filled | map_flags;
                target->resident_pages++;
                aspace_tlb_flush_asid(target->asid);
                return 0;
            }
        }
        void *fresh = aspace_alloc_page((unsigned long)target, va, 1);
        if (!fresh) {
            return -12;
        }
        memset(fresh, 0, 4096);
        *pte = (unsigned long)fresh | map_flags;
        target->resident_pages++;
        aspace_tlb_flush_asid(target->asid);
        return 0;
    }
    if ((entry & (1UL << 7)) == 0) {
        return -13;
    }
    if (cow_bit != 0) {
        if ((target->cow & cow_bit) == 0) {
            return -13;
        }
    } else if (!target->mmap_cow) {
        return -13;
    }
    if (cow_bit == 0 && !(target->mmap_prot[page_index] & OA_PROT_WRITE)) {
        return -13;
    }

    unsigned long old = entry & 0x0000FFFFFFFFF000UL;
    int old_counted = memory_page_entry(entry);
    void *fresh = pmm_alloc();
    if (!fresh) {
        return -12;
    }
    memcpy(fresh, (void *)old, 4096);
    *pte = (unsigned long)fresh | map_flags;
    if (!old_counted) {
        target->resident_pages++;
    }
    aspace_tlb_flush_asid(target->asid);
    aspace_release_page(old);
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
    if (prot & ~(OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC | OA_PROT_NOCACHE)) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte || !mmap_reserved(target, index)) {
            return -22;
        }
        if (target->mmap_shared[index] & OA_MMAP_DEVICE) {
            return -13;
        }
        target->mmap_prot[index] = (unsigned char)prot;
        unsigned long entry = *pte;
        if ((entry & 1UL) == 0) {
            continue;
        }
        unsigned long old = entry & 0x0000FFFFFFFFF000UL;
        unsigned long flags = page_flags((unsigned char)prot);
        if ((prot & OA_PROT_WRITE) && (entry & (1UL << 7))) {
            void *fresh = pmm_alloc();
            if (!fresh) {
                return -12;
            }
            memcpy(fresh, (void *)old, 4096);
            *pte = (unsigned long)fresh | flags;
            aspace_release_page(old);
        } else {
            *pte = old | flags;
        }
    }
    aspace_tlb_flush_asid(target->asid);
    if (prot & OA_PROT_EXEC) {
        __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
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
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte || !mmap_reserved(target, index)) {
            return -22;
        }
        unsigned long entry = *pte;
        if ((entry & 1UL) != 0) {
            *pte = entry | (1UL << 7);
        }
        target->mmap_shared[index] = 0;
    }
    target->mmap_cow = 1;
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_map_page(oa_aspace_t space, unsigned long va,
                    unsigned long pa, unsigned long prot, int shared) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || !pa || (va & 0xFFFUL) ||
        pa < 4096UL) {
        return -22;
    }
    if (va < OA_MMAP_BASE || va >= OA_MMAP_BASE + OA_MMAP_SIZE) {
        return -22;
    }
    if (prot & ~(OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC | OA_PROT_NOCACHE)) {
        return -22;
    }
    unsigned long index = (va - OA_MMAP_BASE) / 4096UL;
    unsigned long *pte = mmap_pte(target, index);
    if (!pte || !mmap_reserved(target, index)) {
        return -22;
    }
    if ((*pte & 1UL) != 0) {
        return -16;
    }
    target->mmap_prot[index] = (unsigned char)prot;
    target->mmap_shared[index] =
        shared ? (unsigned char)(OA_MMAP_SHARED | OA_MMAP_OWNED) : 0;
    *pte = (pa & 0x0000FFFFFFFFF000UL) | page_flags((unsigned char)prot);
    target->resident_pages++;
    aspace_tlb_flush_asid(target->asid);
    if (prot & OA_PROT_EXEC) {
        __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
    }
    return 0;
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
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte) {
            return -22;
        }
        unsigned long entry = *pte;
        int old_counted = memory_page_entry(entry);
        if ((entry & 1UL) != 0) {
            unsigned long old = entry & 0x0000FFFFFFFFF000UL;
            if (!target->mmap_shared[index]) {
                aspace_release_page(old);
            }
        }
        mmap_set(target, index);
        target->mmap_prot[index] = OA_PROT_READ | OA_PROT_WRITE;
        target->mmap_shared[index] = 0;
        *pte = (pa + offset) | OA_PAGE_USER | OA_UXN | OA_PXN;
        if (!old_counted) {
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
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte) {
            return -22;
        }
        if ((*pte & 1UL) != 0) {
            return -16;
        }
    }
    unsigned long shared_flags;
    if (prot & OA_PROT_NOCACHE) {
        shared_flags = (prot & OA_PROT_WRITE) ? OA_PAGE_NC_USER
                                              : OA_PAGE_NC_USER_RO;
        shared_flags |= OA_UXN | OA_PXN;
    } else {
        shared_flags = page_flags((unsigned char)prot);
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte) {
            return -22;
        }
        mmap_set(target, index);
        target->mmap_prot[index] = (unsigned char)prot;
        target->mmap_shared[index] = 1;
        *pte = (pa + offset) | shared_flags;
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
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte) {
            return -22;
        }
        if ((*pte & 1UL) != 0) {
            return -16;
        }
        /* The fixed app MMIO window (0x48600000) shares the mmap VA
         * range. Reserve its pages in the mmap bitmap so demand-paged
         * allocations cannot overwrite the Device mapping. */
        mmap_set(target, index);
        target->mmap_prot[index] = OA_PROT_READ | OA_PROT_WRITE;
        target->mmap_shared[index] = OA_MMAP_DEVICE;
        *pte = (pa + offset) | OA_PAGE_DEVICE_USER | OA_UXN | OA_PXN;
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
        if (!phys_pte_mapped(target, va)) {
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
        *pte = (pa + mapped * 4096UL) | attr | OA_UXN | OA_PXN;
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
    unsigned long attr = OA_PAGE_USER;
    if (type == OA_ASPACE_MAP_DEVICE) {
        attr = OA_PAGE_DEVICE_USER;
    } else if (type == OA_ASPACE_MAP_NONCACHE) {
        attr = OA_PAGE_NC_USER | OA_UXN | OA_PXN;
    }
    return aspace_map_phys_flags(space, pa, size, attr);
}

int aspace_unmap_phys(oa_aspace_t space, unsigned long va, unsigned long size) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || size == 0 || (va & 0xFFFUL) ||
        (size & 0xFFFUL) || va < OA_PHYS_MAP_BASE ||
        va + size < va || va + size > OA_PHYS_MAP_BASE + OA_PHYS_MAP_SIZE) {
        return -22;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096UL) {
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
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long *pte = mmap_pte(target, index);
        if (!pte) {
            continue;
        }
        unsigned long entry = *pte;
        if ((entry & 1UL) != 0) {
            unsigned long old = entry & 0x0000FFFFFFFFF000UL;
            unsigned char kind = target->mmap_shared[index];
            int release = 0;
            if (!(kind & OA_MMAP_SHARED) && !(kind & OA_MMAP_DEVICE)) {
                release = 1;
            } else if (kind & OA_MMAP_OWNED) {
                release = 1;
            }
            if (release) {
                aspace_release_page(old);
            }
            if (memory_page_entry(entry) && target->resident_pages > 0) {
                target->resident_pages--;
            }
        }
        mmap_clear(target, index);
        target->mmap_prot[index] = 0;
        target->mmap_shared[index] = 0;
        *pte = 0;
    }
    aspace_tlb_flush_asid(target->asid);
    return 0;
}

int aspace_unmap_page(oa_aspace_t space, unsigned long va) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used) {
        return -22;
    }
    unsigned long *pte = 0;
    unsigned long index = 0;
    int is_mmap = 0;
    if (va >= OA_CODE_VA && va < OA_CODE_VA + OA_REGION_SIZE) {
        index = (va - OA_CODE_VA) / 4096;
        pte = &((unsigned long *)target->code_l3_pa)[index];
    } else if (va >= OA_STACK_VA && va < OA_STACK_VA + OA_REGION_SIZE) {
        index = (va - OA_STACK_VA) / 4096;
        pte = &((unsigned long *)target->stack_l3_pa)[index];
    } else if (va >= OA_DATA_VA && va < OA_DATA_VA + OA_REGION_SIZE) {
        index = (va - OA_DATA_VA) / 4096;
        pte = &((unsigned long *)target->data_l3_pa)[index];
    } else if (va >= OA_EXT_CODE_BASE &&
               va < OA_EXT_CODE_BASE + OA_EXT_CODE_SIZE) {
        pte = ext_pte(target, va, 0);
        if (!pte) {
            return 0;
        }
    } else if (va >= OA_EXT_DATA_BASE &&
               va < OA_EXT_DATA_BASE + OA_EXT_DATA_SIZE) {
        pte = ext_pte(target, va, 0);
        if (!pte) {
            return 0;
        }
    } else if (va >= OA_MMAP_BASE && va < OA_MMAP_BASE + OA_MMAP_SIZE) {
        index = (va - OA_MMAP_BASE) / 4096;
        pte = mmap_pte(target, index);
        is_mmap = 1;
    } else {
        return 0;
    }
    if (!pte) {
        return 0;
    }
    if ((*pte & 1UL) != 0) {
        if (is_mmap && target->mmap_shared[index]) {
            return 0;
        }
        if (memory_page_entry(*pte) && target->resident_pages > 0) {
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
    unsigned long *pte = 0;
    if (va >= OA_CODE_VA && va < OA_CODE_VA + OA_REGION_SIZE) {
        pte = &((unsigned long *)target->code_l3_pa)[(va - OA_CODE_VA) / 4096];
    } else if (va >= OA_STACK_VA && va < OA_STACK_VA + OA_REGION_SIZE) {
        pte = &((unsigned long *)target->stack_l3_pa)[(va - OA_STACK_VA) / 4096];
    } else if (va >= OA_DATA_VA && va < OA_DATA_VA + OA_REGION_SIZE) {
        pte = &((unsigned long *)target->data_l3_pa)[(va - OA_DATA_VA) / 4096];
    } else if (va >= OA_EXT_CODE_BASE &&
               va < OA_EXT_CODE_BASE + OA_EXT_CODE_SIZE) {
        pte = ext_pte(target, va, 0);
        if (!pte) {
            return 0;
        }
    } else if (va >= OA_EXT_DATA_BASE &&
               va < OA_EXT_DATA_BASE + OA_EXT_DATA_SIZE) {
        pte = ext_pte(target, va, 0);
        if (!pte) {
            return 0;
        }
    } else if (va >= OA_MMAP_BASE && va < OA_MMAP_BASE + OA_MMAP_SIZE) {
        pte = mmap_pte(target, (va - OA_MMAP_BASE) / 4096);
        if (!pte) {
            return 0;
        }
    } else if (va >= OA_PHYS_MAP_BASE &&
               va < OA_PHYS_MAP_BASE + OA_PHYS_MAP_SIZE) {
        unsigned long offset = va - OA_PHYS_MAP_BASE;
        unsigned long l2_index = offset / OA_REGION_SIZE;
        unsigned long *l2 = phys_l2_table(target);
        if (!l2 || l2_index >= OA_PHYS_MAP_L2_ENTRIES ||
            (l2[l2_index] & 3UL) != 3UL) {
            return 0;
        }
        unsigned long *l3 = (unsigned long *)(l2[l2_index] & ~0xFFFUL);
        pte = &l3[(offset % OA_REGION_SIZE) / 4096];
    } else {
        return 0;
    }
    unsigned long entry = *pte;
    if ((entry & 1UL) == 0) {
        return 0;
    }
    return (entry & 0x0000FFFFFFFFF000UL) | (va & 0xFFFUL);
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
    unsigned long ttbr = ((unsigned long)next->asid << 48) | next->l1_pa;
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"(ttbr) : "memory");
    __asm__ volatile("isb" ::: "memory");
    g_current[slot] = next;
    return 0;
}

static void release_region(unsigned long *l3,
                           const unsigned char *shared) {
    for (int i = 0; i < 512; i++) {
        unsigned long entry = l3[i];
        if ((entry & 1UL) == 0) {
            continue;
        }
        if (shared && shared[i]) {
            continue;
        }
        aspace_release_page(entry & 0x0000FFFFFFFFF000UL);
    }
}

static void release_mmap_region(unsigned long *l3,
                                const unsigned char *shared) {
    for (int i = 0; i < 512; i++) {
        unsigned long entry = l3[i];
        if ((entry & 1UL) == 0) {
            continue;
        }
        unsigned char kind = shared ? shared[i] : 0;
        int release = 0;
        if (!(kind & OA_MMAP_SHARED) && !(kind & OA_MMAP_DEVICE)) {
            release = 1;
        } else if (kind & OA_MMAP_OWNED) {
            release = 1;
        }
        if (release) {
            aspace_release_page(entry & 0x0000FFFFFFFFF000UL);
        }
    }
}

static void release_ext_region(oa_aspace_impl_t *target,
                               unsigned long first, unsigned long count) {
    unsigned long *l2 = (unsigned long *)target->l2_pa;
    if (!l2) {
        return;
    }
    for (unsigned long l2i = first; l2i < first + count; l2i++) {
        if ((l2[l2i] & 3UL) != 3UL) {
            continue;
        }
        unsigned long *l3 = (unsigned long *)(l2[l2i] & ~0xFFFUL);
        release_region(l3, 0);
        pmm_free(l3);
        l2[l2i] = 0;
    }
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
    release_region((unsigned long *)target->code_l3_pa, 0);
    release_region((unsigned long *)target->stack_l3_pa, 0);
    release_region((unsigned long *)target->data_l3_pa, 0);
    release_ext_region(target, OA_EXT_CODE_L2_FIRST,
                        OA_EXT_CODE_L2_COUNT);
    release_ext_region(target, OA_EXT_DATA_L2_FIRST,
                        OA_EXT_DATA_L2_COUNT);
    for (unsigned long t = 0; t < OA_MMAP_L3_PAGES; t++) {
        if (!target->mmap_l3_pa[t]) {
            continue;
        }
        release_mmap_region((unsigned long *)target->mmap_l3_pa[t],
                            target->mmap_shared + t * OA_MMAP_L3_ENTRIES);
        pmm_free((void *)target->mmap_l3_pa[t]);
        target->mmap_l3_pa[t] = 0;
    }
    unsigned long *phys_l2 = phys_l2_table(target);
    if (phys_l2) {
        for (unsigned long i = 0; i < OA_PHYS_MAP_L2_ENTRIES; i++) {
            if ((phys_l2[i] & 3UL) == 3UL) {
                pmm_free((void *)(phys_l2[i] & ~0xFFFUL));
            }
        }
    }
    pmm_free((void *)target->l1_pa);
    pmm_free((void *)target->l2_pa);
    for (unsigned int i = 0; i < target->split_l2_count; i++) {
        if (target->split_l2_pa[i]) {
            pmm_free((void *)target->split_l2_pa[i]);
        }
    }
    pmm_free((void *)target->code_l3_pa);
    pmm_free((void *)target->stack_l3_pa);
    pmm_free((void *)target->data_l3_pa);
    if (target->phys_l2_pa) {
        pmm_free((void *)target->phys_l2_pa);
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
