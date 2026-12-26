/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu.v1 public handle ABI.
 *
 * gpu_info_t reports the probed chip identity, the power-up stage bitmask
 * and GPUCC/GMU clock-gating state.  Power-on is best-effort: failures are
 * logged and reflected in power_state so callers can diagnose degraded
 * bring-up without aborting the system.
 */

#ifndef OA_GPU_H
#define OA_GPU_H

typedef struct gpu_info {
    unsigned int chip_id;
    unsigned int power_state;
    unsigned int gmu_rcg_cfg;
    unsigned int hub_rcg_cfg;
    unsigned int cx_gdsc;
    unsigned int cx_gdsc_hw;
} gpu_info_t;

/* gpu_info_t.power_state stage bits. */
#define GPU_POWER_RPMH_CX (1U << 0)
#define GPU_POWER_RPMH_GFX (1U << 1)
#define GPU_POWER_GCC (1U << 2)
#define GPU_POWER_CX_GDSC (1U << 3)
#define GPU_POWER_GMU_RCG (1U << 4)
#define GPU_POWER_HUB_RCG (1U << 5)
#define GPU_POWER_LEAVES (1U << 6)
#define GPU_POWER_CB_CLK (1U << 7)
#define GPU_POWER_MAPPED (1U << 8)
#define GPU_POWER_PROBED (1U << 9)
#define GPU_POWER_CHIP_MATCH (1U << 10)
#define GPU_POWER_GMU_BOOT (1U << 11)
#define GPU_POWER_CP_READY (1U << 12)

int gpu_open(const char *name);
int gpu_close(int dev);
int gpu_info(int dev, gpu_info_t *out);

#endif /* OA_GPU_H */
