/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * WCN6855 endpoint DMA allocator backed by mk_dma_alloc().
 */

#include "wcn_dma.h"
#include "wcn_util.h"
#include "mk.h"

#include <string.h>

#define WCN_DMA_BLOCK       0x4000u
#define WCN_DMA_ARENA_SIZE  (16u * 1024u * 1024u)
/* Gaokun3 board DTS wlan_dma@a0000000 window (128 MiB, below 4 GiB).
 * The first 64 KiB is the PCIe MSI sink; arenas start at 0xa1000000. */
#define WCN_DMA_WINDOW_BASE 0xa1000000ULL
#define WCN_DMA_WINDOW_SIZE 0x07000000ULL
#define WCN_DMA_MAX_ARENAS  6u
#define WCN_DMA_BLOCKS      (WCN_DMA_ARENA_SIZE / WCN_DMA_BLOCK)

struct wcn_dma_arena {
    uint8_t *va;
    uint64_t pa;
    uint32_t size;
    uint32_t blocks;
    unsigned pool;
    int valid;
    uint8_t used[(WCN_DMA_BLOCKS + 7u) / 8u];
    uint16_t count[WCN_DMA_BLOCKS];
};

static struct wcn_dma_arena g_arenas[WCN_DMA_MAX_ARENAS];
static uint64_t g_window_next = WCN_DMA_WINDOW_BASE;

static int bit_used(const struct wcn_dma_arena *a, unsigned i) {
    return (a->used[i >> 3] >> (i & 7u)) & 1u;
}

static void set_used(struct wcn_dma_arena *a, unsigned i, int on) {
    if (on) {
        a->used[i >> 3] |= (uint8_t)(1u << (i & 7u));
    } else {
        a->used[i >> 3] &= (uint8_t)~(1u << (i & 7u));
    }
}

static int arena_alloc(unsigned pool) {
    unsigned slot;
    for (slot = 0; slot < WCN_DMA_MAX_ARENAS; slot++) {
        if (!g_arenas[slot].valid) {
            break;
        }
    }
    if (slot == WCN_DMA_MAX_ARENAS) {
        wcn_log("wcn: DMA arenas exhausted (pool=%u)\n", pool);
        return -1;
    }
    struct wcn_dma_arena *a = &g_arenas[slot];
    memset(a, 0, sizeof(*a));
    /* Prefer the Gaokun3 reserved DMA window; fall back to mk_dma_alloc(). */
    if (g_window_next <= WCN_DMA_WINDOW_BASE + WCN_DMA_WINDOW_SIZE &&
        WCN_DMA_ARENA_SIZE <=
            (WCN_DMA_WINDOW_BASE + WCN_DMA_WINDOW_SIZE) - g_window_next) {
        uint64_t pa = g_window_next;
        long va = mk_map_noncache((unsigned long)pa, WCN_DMA_ARENA_SIZE);
        if (va > 0) {
            g_window_next += WCN_DMA_ARENA_SIZE;
            a->va = (uint8_t *)(uintptr_t)va;
            a->pa = pa;
            a->size = WCN_DMA_ARENA_SIZE;
            a->blocks = WCN_DMA_BLOCKS;
            a->pool = pool;
            a->valid = 1;
            wcn_log("wcn: DMA arena%u window va=%lx pa=%llx size=%x\n",
                    slot, (unsigned long)va,
                    (unsigned long long)a->pa, a->size);
            return (int)slot;
        }
        wcn_log("wcn: wlan_dma map failed pa=%llx rc=%ld\n",
                (unsigned long long)pa, va);
    }
    /* Prefer a 16 MiB-aligned arena so any WCN6855 coherent segment
     * alignment (up to 16 MiB) can be satisfied inside the arena. */
    long va = mk_dma_alloc(WCN_DMA_ARENA_SIZE, WCN_DMA_ARENA_SIZE);
    if (va <= 0) {
        va = mk_dma_alloc(WCN_DMA_ARENA_SIZE, 8u * 1024u * 1024u);
    }
    if (va <= 0) {
        va = mk_dma_alloc(WCN_DMA_ARENA_SIZE, WCN_DMA_BLOCK);
    }
    if (va <= 0) {
        wcn_log("wcn: mk_dma_alloc(%x, align) failed rc=%ld\n",
                WCN_DMA_ARENA_SIZE, va);
        return -1;
    }
    long pa = mk_phys((const void *)(uintptr_t)va);
    if (pa <= 0) {
        wcn_log("wcn: mk_phys failed rc=%ld\n", pa);
        return -1;
    }
    if ((uint64_t)pa + WCN_DMA_ARENA_SIZE > 0x100000000ULL) {
        wcn_log("wcn: DMA arena pa=%llx outside 4 GiB window\n",
                (unsigned long long)pa);
        return -1;
    }
    memset(a, 0, sizeof(*a));
    a->va = (uint8_t *)(uintptr_t)va;
    a->pa = (uint64_t)pa;
    a->size = WCN_DMA_ARENA_SIZE;
    a->blocks = WCN_DMA_BLOCKS;
    a->pool = pool;
    a->valid = 1;
    wcn_log("wcn: DMA arena%u pool=%u va=%lx pa=%llx size=%x\n", slot, pool,
            (unsigned long)va, (unsigned long long)a->pa, a->size);
    return (int)slot;
}

static ewokos_addr_t alloc_in_arena(struct wcn_dma_arena *a, unsigned blocks,
                                    uint32_t alignment, unsigned pool) {
    unsigned align_blocks = alignment / WCN_DMA_BLOCK;
    if (align_blocks == 0) {
        align_blocks = 1;
    }
    if (a->pool != pool || blocks == 0 || blocks > a->blocks) {
        return 0;
    }
    uint64_t base_block = a->pa / WCN_DMA_BLOCK;
    for (unsigned i = 0; i + blocks <= a->blocks; i++) {
        if (align_blocks > 1 && ((base_block + i) % align_blocks) != 0) {
            continue;
        }
        unsigned j = 0;
        while (j < blocks && !bit_used(a, i + j)) {
            j++;
        }
        if (j != blocks) {
            continue;
        }
        for (j = 0; j < blocks; j++) {
            set_used(a, i + j, 1);
        }
        a->count[i] = (uint16_t)blocks;
        memset(a->va + (uint64_t)i * WCN_DMA_BLOCK, 0,
               (size_t)blocks * WCN_DMA_BLOCK);
        return (ewokos_addr_t)(uintptr_t)(a->va + (uint64_t)i * WCN_DMA_BLOCK);
    }
    return 0;
}

ewokos_addr_t dma_alloc_aligned(unsigned pool, uint32_t size,
                                uint32_t alignment) {
    if (size == 0) {
        return 0;
    }
    if (alignment < WCN_DMA_BLOCK) {
        alignment = WCN_DMA_BLOCK;
    }
    /* Round alignment up to a power of two. */
    uint32_t a = WCN_DMA_BLOCK;
    while (a < alignment && a < WCN_DMA_ARENA_SIZE) {
        a <<= 1;
    }
    alignment = a;
    if (alignment > WCN_DMA_ARENA_SIZE) {
        wcn_log("wcn: DMA alignment %x too large\n", alignment);
        return 0;
    }
    uint64_t rounded = ((uint64_t)size + WCN_DMA_BLOCK - 1) &
                       ~(uint64_t)(WCN_DMA_BLOCK - 1);
    if (rounded == 0 || rounded > WCN_DMA_ARENA_SIZE) {
        wcn_log("wcn: DMA allocation %x too large\n", size);
        return 0;
    }
    unsigned blocks = (unsigned)(rounded / WCN_DMA_BLOCK);
    for (unsigned pass = 0; pass < WCN_DMA_MAX_ARENAS; pass++) {
        for (unsigned i = 0; i < WCN_DMA_MAX_ARENAS; i++) {
            if (g_arenas[i].valid && g_arenas[i].pool == pool) {
                ewokos_addr_t va = alloc_in_arena(&g_arenas[i], blocks,
                                                  alignment, pool);
                if (va) {
                    return va;
                }
            }
        }
        if (arena_alloc(pool) < 0) {
            break;
        }
    }
    wcn_log("wcn: DMA allocation failed pool=%u size=%x align=%x\n", pool,
            size, alignment);
    return 0;
}

ewokos_addr_t dma_alloc(unsigned pool, uint32_t size) {
    return dma_alloc_aligned(pool, size, WCN_DMA_BLOCK);
}

uint64_t dma_phy_addr(unsigned pool, ewokos_addr_t address) {
    (void)pool;
    uintptr_t va = (uintptr_t)address;
    for (unsigned i = 0; i < WCN_DMA_MAX_ARENAS; i++) {
        struct wcn_dma_arena *a = &g_arenas[i];
        if (!a->valid) {
            continue;
        }
        uintptr_t base = (uintptr_t)a->va;
        if (va >= base && va < base + a->size) {
            return a->pa + (uint64_t)(va - base);
        }
    }
    return 0;
}

void dma_free(unsigned pool, ewokos_addr_t address) {
    (void)pool;
    if (!address) {
        return;
    }
    uintptr_t va = (uintptr_t)address;
    for (unsigned i = 0; i < WCN_DMA_MAX_ARENAS; i++) {
        struct wcn_dma_arena *a = &g_arenas[i];
        if (!a->valid) {
            continue;
        }
        uintptr_t base = (uintptr_t)a->va;
        if (va < base || va >= base + a->size) {
            continue;
        }
        unsigned off = (unsigned)((va - base) / WCN_DMA_BLOCK);
        if ((va - base) % WCN_DMA_BLOCK || off >= a->blocks) {
            return;
        }
        unsigned blocks = a->count[off];
        if (!blocks) {
            return;
        }
        for (unsigned j = 0; j < blocks && off + j < a->blocks; j++) {
            set_used(a, off + j, 0);
            a->count[off + j] = 0;
        }
        a->count[off] = 0;
        return;
    }
}

void wcn_dma_session_reset(void) {
    for (unsigned i = 0; i < WCN_DMA_MAX_ARENAS; i++) {
        struct wcn_dma_arena *a = &g_arenas[i];
        if (!a->valid || a->pool != DMA_POOL_SESSION) {
            continue;
        }
        memset(a->used, 0, sizeof(a->used));
        memset(a->count, 0, sizeof(a->count));
    }
}
