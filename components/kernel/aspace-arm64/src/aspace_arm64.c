/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "aspace.h"
#include "pmm.h"
#include "cpu.h"

#define OA_ASPACE_MAX 8
#define OA_USER_PA_BASE 0x50000000UL
#define OA_USER_PA_STEP 0x200000UL
#define OA_BLOCK_POOL (OA_ASPACE_MAX * 3)

#define OA_BLOCK_KERNEL 0x705UL
#define OA_BLOCK_USER 0x745UL
#define OA_BLOCK_USER_RO 0x7C5UL
#define OA_UXN (1UL << 54)
#define OA_PXN (1UL << 53)

#define OA_CODE_VA 0x48000000UL
#define OA_STACK_VA 0x48200000UL
#define OA_DATA_VA 0x48400000UL
#define OA_MMAP_BASE 0x48600000UL
#define OA_MMAP_SIZE 0x200000UL
#define OA_PAGE_USER 0x747UL
#define OA_PAGE_USER_RO 0x7C7UL
#define OA_COW_STACK 0x1U
#define OA_COW_DATA 0x2U

typedef struct {
    int used;
    unsigned long l1_pa;
    unsigned long l2_pa;
    unsigned long l3_pa;
    unsigned long stack_l3_pa;
    unsigned long data_l3_pa;
    unsigned long code_pa;
    unsigned long stack_pa;
    unsigned long data_pa;
    unsigned int cow;
    unsigned int mmap_cow;
} oa_aspace_impl_t;

static oa_aspace_impl_t g_spaces[OA_ASPACE_MAX];
static oa_aspace_impl_t *g_current;
static unsigned long g_next_pa = OA_USER_PA_BASE;
static unsigned long g_block_pool[OA_BLOCK_POOL];
static unsigned int g_block_refs[OA_BLOCK_POOL];
static int g_block_pool_count;

void *memset(void *dst, int c, unsigned long n);
void *memcpy(void *dst, const void *src, unsigned long n);

static int block_index(unsigned long pa) {
    if (pa < OA_USER_PA_BASE) {
        return -1;
    }
    unsigned long index = (pa - OA_USER_PA_BASE) / OA_USER_PA_STEP;
    if (index >= OA_BLOCK_POOL) {
        return -1;
    }
    return (int)index;
}

static int alloc_block(unsigned long *out) {
    if (g_block_pool_count > 0) {
        *out = g_block_pool[--g_block_pool_count];
        int index = block_index(*out);
        if (index >= 0) {
            g_block_refs[index] = 1;
        }
        return 0;
    }
    if (g_next_pa + OA_USER_PA_STEP > 0x80000000UL) {
        return -1;
    }
    *out = g_next_pa;
    g_next_pa += OA_USER_PA_STEP;
    int index = block_index(*out);
    if (index >= 0) {
        g_block_refs[index] = 1;
    }
    return 0;
}

static void retain_block(unsigned long pa) {
    int index = block_index(pa);
    if (index >= 0) {
        g_block_refs[index]++;
    }
}

static void release_block(unsigned long pa) {
    int index = block_index(pa);
    if (index < 0 || g_block_refs[index] == 0) {
        return;
    }
    g_block_refs[index]--;
    if (g_block_refs[index] == 0 && g_block_pool_count < OA_BLOCK_POOL) {
        g_block_pool[g_block_pool_count++] = pa;
    }
}

static void share_region(unsigned long *src_l3, unsigned long *dst_l3,
                         unsigned int cow_bit, unsigned int *cow) {
    for (int i = 0; i < 512; i++) {
        unsigned long entry = src_l3[i];
        if ((entry & 1UL) == 0) {
            dst_l3[i] = 0;
            continue;
        }
        unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
        if (pa < OA_USER_PA_BASE) {
            pmm_retain_page(pa);
        }
        src_l3[i] = pa | OA_PAGE_USER_RO | OA_UXN | OA_PXN;
        dst_l3[i] = src_l3[i];
    }
    *cow |= cow_bit;
}

oa_aspace_t aspace_create(void) {
    oa_aspace_impl_t *space = 0;
    for (int i = 0; i < OA_ASPACE_MAX; i++) {
        if (!g_spaces[i].used) {
            space = &g_spaces[i];
            break;
        }
    }
    if (!space) {
        return 0;
    }

    void *l1 = pmm_alloc();
    void *l2 = pmm_alloc();
    void *l3 = pmm_alloc();
    void *sl3 = pmm_alloc();
    void *dl3 = pmm_alloc();
    unsigned long code_pa = 0;
    unsigned long stack_pa = 0;
    unsigned long data_pa = 0;
    if (!l1 || !l2 || !l3 || !sl3 || !dl3 ||
        alloc_block(&code_pa) != 0 ||
        alloc_block(&stack_pa) != 0 ||
        alloc_block(&data_pa) != 0) {
        if (l1) {
            pmm_free(l1);
        }
        if (l2) {
            pmm_free(l2);
        }
        if (l3) {
            pmm_free(l3);
        }
        if (sl3) {
            pmm_free(sl3);
        }
        if (dl3) {
            pmm_free(dl3);
        }
        if (code_pa) {
            release_block(code_pa);
        }
        if (stack_pa) {
            release_block(stack_pa);
        }
        if (data_pa) {
            release_block(data_pa);
        }
        return 0;
    }

    unsigned long *l1p = (unsigned long *)l1;
    unsigned long *l2p = (unsigned long *)l2;
    unsigned long *l3p = (unsigned long *)l3;
    unsigned long *sl3p = (unsigned long *)sl3;
    unsigned long *dl3p = (unsigned long *)dl3;
    memset(l1p, 0, 4096);
    memset(l2p, 0, 4096);
    memset(l3p, 0, 4096);
    memset(sl3p, 0, 4096);
    memset(dl3p, 0, 4096);

    for (int i = 0; i < 64; i++) {
        l2p[i] = (0x40000000UL + (unsigned long)i * OA_USER_PA_STEP)
                 | OA_BLOCK_KERNEL | OA_UXN;
    }
    for (int i = 0; i < 512; i++) {
        sl3p[i] = (stack_pa + (unsigned long)i * 4096UL)
                  | OA_PAGE_USER | OA_UXN | OA_PXN;
        dl3p[i] = (data_pa + (unsigned long)i * 4096UL)
                  | OA_PAGE_USER | OA_UXN | OA_PXN;
    }
    l2p[64] = code_pa | OA_BLOCK_USER;           /* per-process code */
    l2p[65] = (unsigned long)sl3 | 0x3UL;        /* per-process stack, 4 KiB pages */
    l2p[66] = (unsigned long)dl3 | 0x3UL;        /* per-process data, 4 KiB pages */
    l2p[67] = (unsigned long)l3 | 0x3UL;         /* 4 KiB mmap region */

    l1p[0] = 0x00000000UL | 0x401UL;
    l1p[1] = (unsigned long)l2 | 0x3UL;
    l1p[2] = 0x80000000UL | OA_BLOCK_KERNEL;

    space->used = 1;
    space->l1_pa = (unsigned long)l1;
    space->l2_pa = (unsigned long)l2;
    space->l3_pa = (unsigned long)l3;
    space->stack_l3_pa = (unsigned long)sl3;
    space->data_l3_pa = (unsigned long)dl3;
    space->code_pa = code_pa;
    space->stack_pa = stack_pa;
    space->data_pa = data_pa;
    space->cow = 0;
    space->mmap_cow = 0;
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
    release_block(dst->code_pa);
    release_block(dst->stack_pa);
    release_block(dst->data_pa);

    retain_block(src->code_pa);
    retain_block(src->stack_pa);
    retain_block(src->data_pa);
    dst->code_pa = src->code_pa;
    dst->stack_pa = src->stack_pa;
    dst->data_pa = src->data_pa;

    unsigned long *src_l2 = (unsigned long *)src->l2_pa;
    unsigned long *dst_l2 = (unsigned long *)dst->l2_pa;
    src_l2[64] = src->code_pa | OA_BLOCK_USER_RO;
    dst_l2[64] = src->code_pa | OA_BLOCK_USER_RO;
    share_region((unsigned long *)src->stack_l3_pa,
                 (unsigned long *)dst->stack_l3_pa,
                 OA_COW_STACK, &src->cow);
    share_region((unsigned long *)src->data_l3_pa,
                 (unsigned long *)dst->data_l3_pa,
                 OA_COW_DATA, &src->cow);
    dst->cow = OA_COW_STACK | OA_COW_DATA;

    unsigned long *src_l3 = (unsigned long *)src->l3_pa;
    unsigned long *dst_l3 = (unsigned long *)dst->l3_pa;
    for (int i = 0; i < 512; i++) {
        unsigned long entry = src_l3[i];
        if ((entry & 1UL) == 0) {
            continue;
        }
        unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
        pmm_retain_page(pa);
        src_l3[i] = pa | OA_PAGE_USER_RO | OA_UXN | OA_PXN;
        dst_l3[i] = src_l3[i];
    }
    src->mmap_cow = 1;
    dst->mmap_cow = 1;

    __asm__ volatile("tlbi vmalle1" ::: "memory");
    cpu_barrier();
    return handle;
}

int aspace_handle_fault(oa_aspace_t space, unsigned long va) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || target != g_current) {
        return -22;
    }
    if (va >= OA_CODE_VA && va < OA_CODE_VA + OA_USER_PA_STEP) {
        return -13;
    }

    unsigned long *l3;
    unsigned long *block_pa;
    unsigned int cow_bit;
    unsigned long page_index;
    if (va >= OA_STACK_VA && va < OA_STACK_VA + OA_USER_PA_STEP) {
        l3 = (unsigned long *)target->stack_l3_pa;
        block_pa = &target->stack_pa;
        cow_bit = OA_COW_STACK;
        page_index = (va - OA_STACK_VA) / 4096;
    } else if (va >= OA_DATA_VA && va < OA_DATA_VA + OA_USER_PA_STEP) {
        l3 = (unsigned long *)target->data_l3_pa;
        block_pa = &target->data_pa;
        cow_bit = OA_COW_DATA;
        page_index = (va - OA_DATA_VA) / 4096;
    } else if (va >= OA_MMAP_BASE && va < OA_MMAP_BASE + OA_MMAP_SIZE) {
        l3 = (unsigned long *)target->l3_pa;
        block_pa = 0;
        cow_bit = 0;
        page_index = (va - OA_MMAP_BASE) / 4096;
    } else {
        return -22;
    }

    unsigned long entry = l3[page_index];
    unsigned long old = entry & 0x0000FFFFFFFFF000UL;
    if ((entry & 1UL) == 0 || (entry & (1UL << 7)) == 0) {
        return -13;
    }
    if (cow_bit != 0 && (target->cow & cow_bit) == 0) {
        return -13;
    }
    if (cow_bit == 0 && !target->mmap_cow) {
        return -13;
    }

    void *fresh = pmm_alloc();
    if (!fresh) {
        return -12;
    }
    memcpy(fresh, (void *)(va & ~0xFFFUL), 4096);
    l3[page_index] = (unsigned long)fresh | OA_PAGE_USER | OA_UXN | OA_PXN;
    __asm__ volatile("tlbi vmalle1" ::: "memory");
    cpu_barrier();

    if (old < OA_USER_PA_BASE) {
        pmm_release_page(old);
    } else if (block_pa && *block_pa) {
        int mapped = 0;
        for (int i = 0; i < 512; i++) {
            unsigned long candidate = l3[i];
            if ((candidate & 1UL) == 0) {
                continue;
            }
            if ((candidate & 0x0000FFFFFFFFF000UL) >= OA_USER_PA_BASE) {
                mapped = 1;
                break;
            }
        }
        if (!mapped) {
            release_block(*block_pa);
            *block_pa = 0;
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
    unsigned long *l3 = (unsigned long *)target->l3_pa;
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long entry = l3[index];
        if ((entry & 1UL) != 0) {
            unsigned long old = entry & 0x0000FFFFFFFFF000UL;
            pmm_release_page(old);
        }
        l3[index] = (pa + offset) | OA_PAGE_USER | OA_UXN | OA_PXN;
    }
    __asm__ volatile("tlbi vmalle1" ::: "memory");
    cpu_barrier();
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
    unsigned long *l3 = (unsigned long *)target->l3_pa;
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long index = (va + offset - OA_MMAP_BASE) / 4096;
        unsigned long entry = l3[index];
        if ((entry & 1UL) != 0) {
            unsigned long old = entry & 0x0000FFFFFFFFF000UL;
            pmm_release_page(old);
        }
        l3[index] = 0;
    }
    __asm__ volatile("tlbi vmalle1" ::: "memory");
    cpu_barrier();
    return 0;
}

int aspace_switch(oa_aspace_t space) {
    oa_aspace_impl_t *next = (oa_aspace_impl_t *)space;
    if (!next || !next->used) {
        return -22;
    }
    __asm__ volatile("msr ttbr0_el1, %0" :: "r"(next->l1_pa) : "memory");
    __asm__ volatile("tlbi vmalle1" ::: "memory");
    cpu_barrier();
    g_current = next;
    return 0;
}

static void release_region(unsigned long *l3, unsigned long *block_pa) {
    int block_pages = 0;
    for (int i = 0; i < 512; i++) {
        unsigned long entry = l3[i];
        if ((entry & 1UL) == 0) {
            continue;
        }
        unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
        if (pa >= OA_USER_PA_BASE) {
            block_pages = 1;
        } else {
            pmm_release_page(pa);
        }
    }
    if (block_pages && *block_pa) {
        release_block(*block_pa);
    }
    *block_pa = 0;
}

int aspace_destroy(oa_aspace_t space) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || target == g_current) {
        return -22;
    }
    release_region((unsigned long *)target->stack_l3_pa, &target->stack_pa);
    release_region((unsigned long *)target->data_l3_pa, &target->data_pa);
    unsigned long *l3 = (unsigned long *)target->l3_pa;
    for (int i = 0; i < 512; i++) {
        unsigned long entry = l3[i];
        if ((entry & 1UL) != 0) {
            unsigned long pa = entry & 0x0000FFFFFFFFF000UL;
            pmm_release_page(pa);
        }
    }
    pmm_free((void *)target->l1_pa);
    pmm_free((void *)target->l2_pa);
    pmm_free((void *)target->l3_pa);
    pmm_free((void *)target->stack_l3_pa);
    pmm_free((void *)target->data_l3_pa);
    release_block(target->code_pa);
    target->used = 0;
    return 0;
}

oa_aspace_t aspace_current(void) {
    return (oa_aspace_t)g_current;
}
