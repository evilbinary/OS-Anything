/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * WCN6855 endpoint DMA allocator for the EL0 driver.
 *
 * All memory is mapped Normal non-cacheable through mk_dma_alloc() and lies
 * below 4 GiB (the kernel PMM only manages low RAM on sc8280xp).  A small
 * block allocator sub-allocates 16 KiB-aligned blocks from 16 MiB arenas so
 * controller restarts reuse the same mapping window.
 */

#ifndef OA_WCN_DMA_H
#define OA_WCN_DMA_H

#include <stdint.h>

typedef uint64_t ewokos_addr_t;

#define DMA_POOL_RETAINED 0
#define DMA_POOL_SESSION 1

/* 16 KiB aligned allocation, matching the Q8B WCN6855 owner contract. */
ewokos_addr_t dma_alloc(unsigned pool, uint32_t size);

/* Allocate with an explicit power-of-two alignment (up to the arena size).
 * The returned address is both CPU- and bus-visible and aligned. */
ewokos_addr_t dma_alloc_aligned(unsigned pool, uint32_t size,
                                uint32_t alignment);

uint64_t dma_phy_addr(unsigned pool, ewokos_addr_t address);
void dma_free(unsigned pool, ewokos_addr_t address);
void wcn_dma_session_reset(void);

#endif /* OA_WCN_DMA_H */
