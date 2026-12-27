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

#include "gpu_ops.h"
#include "gpu_low_core.h"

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

/* Shared CP/PM4 and composition entry points between translation units. */
uint32_t gpu_pm4_pkt4(uint32_t reg, uint32_t count);
uint32_t gpu_pm4_pkt7(uint32_t opcode, uint32_t count);
typedef struct gpu_ring_ib {
    uint64_t pa;
    uint32_t dwords;
} gpu_ring_ib_t;

int gpu_submit_ib(const uint32_t *cmds, uint32_t dwords);
int gpu_submit_ib_phys(uint64_t ib_pa, uint32_t dwords);
int gpu_ring_submit_ibs(const gpu_ring_ib_t *ibs, uint32_t count,
                        uint32_t *out_seq);
int gpu_ring_poll_seq(uint32_t seq);
int gpu_ring_wait_seq(uint32_t seq, uint32_t timeout_ms);
uint64_t gpu_scratch_pa(void);
bool gpu_core_comp_ready(void);
int gpu_dev_instance(int dev);
int gpu_core_get_param(uint32_t param, uint64_t *out);

extern const oa_gpu_comp_ops_t gpu_sc8280xp_comp_ops;
extern const oa_gpu_low_backend_t gpu_sc8280xp_low_backend;
int gpu_a2d_selftest(void);
int gpu_low_selftest(void);

/* Program the Adreno SMMU: CB1 for GMU buffers and CB0 identity map. */
int gpu_smmu_init(const gpu_dma_buf_t *gmu_icache,
                  const gpu_dma_buf_t *gmu_dummy,
                  const gpu_dma_buf_t *gmu_debug,
                  const gpu_dma_buf_t *gmu_log,
                  const gpu_dma_buf_t *gmu_hfi);

#endif /* OA_GPU_SC8280XP_INTERNAL_H */
