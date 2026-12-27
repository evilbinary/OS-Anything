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

/*
 * Vendor-neutral GPU composition ABI.
 *
 * Surfaces are linear pixel buffers addressed by physical address so the GPU
 * can read/write them through its IOMMU.  The generic API only describes
 * geometry, stride and pixel format; each GPU driver maps those to its own
 * 2D/blitter/firmware commands.  Unsupported operations return OA_ENOTSUP so
 * callers can fall back to their software path.
 */
#define GPU_FMT_UNKNOWN 0U
#define GPU_FMT_ARGB8888 1U /* 0xAARRGGBB word, little-endian bytes B,G,R,A */
#define GPU_FMT_XRGB8888 2U
#define GPU_FMT_RGB565 3U

/* gpu_comp_caps_t.flags capability bits. */
#define GPU_COMP_FILL (1U << 0)
#define GPU_COMP_COPY (1U << 1)
#define GPU_COMP_SCALE (1U << 2)
#define GPU_COMP_BLEND (1U << 3)
#define GPU_COMP_SYNC (1U << 4)
#define GPU_COMP_ROTATE (1U << 5)

/* gpu_comp_blit() flags. */
#define GPU_BLIT_ALPHA (1U << 0)    /* per-pixel source-over alpha blend */
#define GPU_BLIT_BILINEAR (1U << 1) /* bilinear filter when scaling */
/* Rotate the source rectangle clockwise, then scale it to dst_rect.
 * At most one rotation bit may be set. */
#define GPU_BLIT_ROT90 (1U << 2)
#define GPU_BLIT_ROT180 (1U << 3)
#define GPU_BLIT_ROT270 (1U << 4)
#define GPU_BLIT_ROT_MASK (GPU_BLIT_ROT90 | GPU_BLIT_ROT180 | GPU_BLIT_ROT270)

#define GPU_COMP_MAX_DIM 16384U

typedef struct gpu_surface {
    unsigned long long phys; /* physical base address */
    unsigned int width;
    unsigned int height;
    unsigned int stride; /* bytes per row */
    unsigned int format;
} gpu_surface_t;

typedef struct gpu_rect {
    unsigned int x;
    unsigned int y;
    unsigned int width;
    unsigned int height;
} gpu_rect_t;

typedef struct gpu_comp_caps {
    unsigned int flags;
    unsigned int formats; /* bitmask indexed by GPU_FMT_* */
    unsigned int max_width;
    unsigned int max_height;
    unsigned int align; /* required phys/stride alignment in bytes */
    unsigned int reserved;
} gpu_comp_caps_t;

int gpu_open(const char *name);
int gpu_close(int dev);
int gpu_info(int dev, gpu_info_t *out);
int gpu_comp_caps(int dev, gpu_comp_caps_t *out);
int gpu_comp_fill(int dev, const gpu_surface_t *dst, const gpu_rect_t *rect,
                  unsigned int color);
int gpu_comp_blit(int dev, const gpu_surface_t *src,
                  const gpu_rect_t *src_rect, const gpu_surface_t *dst,
                  const gpu_rect_t *dst_rect, unsigned int flags);
int gpu_comp_sync(int dev);

#endif /* OA_GPU_H */
