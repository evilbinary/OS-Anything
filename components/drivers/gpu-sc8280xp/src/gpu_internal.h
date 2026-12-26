/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * Internal interfaces shared by the SC8280XP GPU driver translation units.
 */

#ifndef OA_GPU_SC8280XP_INTERNAL_H
#define OA_GPU_SC8280XP_INTERNAL_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t *va;
    uint64_t pa;
    uint32_t size;
} gpu_dma_buf_t;

/* GMU IOVA windows (also used by the SMMU CB1 mapper). */
#define ADRENO_GMU_ICACHE_IOVA 0x00004000u
#define ADRENO_GMU_ICACHE_SIZE (16u * 1024u * 1024u - 16u * 1024u)
#define ADRENO_GMU_LOG_IOVA 0x60002000u
#define ADRENO_GMU_LOG_SIZE (16u * 1024u)
#define ADRENO_GMU_HFI_IOVA 0x60006000u
#define ADRENO_GMU_HFI_SIZE (16u * 1024u)
#define ADRENO_GMU_DUMMY_IOVA 0x60000000u
#define ADRENO_GMU_DUMMY_SIZE (8u * 1024u)
#define ADRENO_GMU_DEBUG_IOVA 0x60400000u
#define ADRENO_GMU_DEBUG_SIZE (28u * 1024u)

uintptr_t gpu_mmio_base(void);
uint32_t gpu_mmio_read(uintptr_t address);
void gpu_mmio_write(uintptr_t address, uint32_t value);

void gpu_log(const char *format, ...);
void gpu_delay_us(unsigned microseconds);
void gpu_dmb(void);
int gpu_dma_alloc(gpu_dma_buf_t *buf, uint32_t size, const char *name);

/* Program the Adreno SMMU: CB1 for GMU buffers and CB0 identity map. */
int gpu_smmu_init(const gpu_dma_buf_t *gmu_icache,
                  const gpu_dma_buf_t *gmu_dummy,
                  const gpu_dma_buf_t *gmu_debug,
                  const gpu_dma_buf_t *gmu_log,
                  const gpu_dma_buf_t *gmu_hfi);

#endif /* OA_GPU_SC8280XP_INTERNAL_H */
