/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "aspace.h"
#include "pmm.h"
#include "cpu.h"

#define OA_ASPACE_MAX 8
#define OA_USER_PA_BASE 0x50000000UL
#define OA_USER_PA_STEP 0x200000UL

#define OA_BLOCK_KERNEL 0x705UL
#define OA_BLOCK_USER 0x745UL
#define OA_UXN (1UL << 54)
#define OA_PXN (1UL << 53)

typedef struct {
    int used;
    unsigned long l1_pa;
    unsigned long l2_pa;
    unsigned long stack_pa;
    unsigned long data_pa;
} oa_aspace_impl_t;

static oa_aspace_impl_t g_spaces[OA_ASPACE_MAX];
static oa_aspace_impl_t *g_current;
static unsigned long g_next_pa = OA_USER_PA_BASE;

void *memset(void *dst, int c, unsigned long n);

static int alloc_block(unsigned long *out) {
    if (g_next_pa + OA_USER_PA_STEP > 0x80000000UL) {
        return -1;
    }
    *out = g_next_pa;
    g_next_pa += OA_USER_PA_STEP;
    return 0;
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
    unsigned long stack_pa;
    unsigned long data_pa;
    if (!l1 || !l2 || alloc_block(&stack_pa) != 0 || alloc_block(&data_pa) != 0) {
        if (l1) {
            pmm_free(l1);
        }
        if (l2) {
            pmm_free(l2);
        }
        return 0;
    }

    unsigned long *l1p = (unsigned long *)l1;
    unsigned long *l2p = (unsigned long *)l2;
    memset(l1p, 0, 4096);
    memset(l2p, 0, 4096);

    for (int i = 0; i < 64; i++) {
        l2p[i] = (0x40000000UL + (unsigned long)i * OA_USER_PA_STEP)
                 | OA_BLOCK_KERNEL | OA_UXN;
    }
    l2p[64] = 0x48000000UL | OA_BLOCK_USER;              /* shared user code */
    l2p[65] = stack_pa | OA_BLOCK_USER | OA_UXN | OA_PXN; /* per-process stack */
    l2p[66] = data_pa | OA_BLOCK_USER | OA_UXN | OA_PXN;  /* per-process data */

    l1p[0] = 0x00000000UL | 0x401UL;
    l1p[1] = (unsigned long)l2 | 0x3UL;
    l1p[2] = 0x80000000UL | OA_BLOCK_KERNEL;

    space->used = 1;
    space->l1_pa = (unsigned long)l1;
    space->l2_pa = (unsigned long)l2;
    space->stack_pa = stack_pa;
    space->data_pa = data_pa;
    return (oa_aspace_t)space;
}

int aspace_map(oa_aspace_t space, unsigned long va, unsigned long pa,
               unsigned long size, unsigned long flags) {
    (void)space;
    (void)va;
    (void)pa;
    (void)size;
    (void)flags;
    return -95;
}

int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size) {
    (void)space;
    (void)va;
    (void)size;
    return -95;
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

int aspace_destroy(oa_aspace_t space) {
    oa_aspace_impl_t *target = (oa_aspace_impl_t *)space;
    if (!target || !target->used || target == g_current) {
        return -22;
    }
    pmm_free((void *)target->l1_pa);
    pmm_free((void *)target->l2_pa);
    target->used = 0;
    return 0;
}

oa_aspace_t aspace_current(void) {
    return (oa_aspace_t)g_current;
}
