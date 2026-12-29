/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal MSM DRM adapter: translates the subset of msm_drm.h ioctls used
 * by Mesa freedreno/Gallium to the generic gpu-low ABI.  The softpin path
 * is used (version >= FD_VERSION_SOFTPIN), so submit commands carry no
 * relocations and BO GPU VAs are identity-mapped physical addresses.
 */

#include "oa_drm_msm.h"
#include "xf86drm.h"
#include "gpu.h"
#include "gpu_low.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

extern void *calloc(unsigned long count, unsigned long size);
extern void free(void *ptr);

/* libuser memory helpers (kept as extern so host tests can stub them). */
extern long mk_dma_alloc(unsigned long size, unsigned long align);
extern long mk_phys(const void *va);
extern long mk_unmap_phys(unsigned long va, unsigned long size);
extern long mk_monotonic_ms(void);
char oa_drm_msm_dump_buf[131072];
unsigned int oa_drm_msm_dump_len;

static void dump_puts(const char *text) {
    while (*text && oa_drm_msm_dump_len < sizeof(oa_drm_msm_dump_buf)) {
        oa_drm_msm_dump_buf[oa_drm_msm_dump_len++] = *text++;
    }
}

static void dump_hex(uint32_t value, int digits) {
    static const char hex[] = "0123456789abcdef";
    for (int i = digits - 1; i >= 0; i--) {
        if (oa_drm_msm_dump_len < sizeof(oa_drm_msm_dump_buf)) {
            oa_drm_msm_dump_buf[oa_drm_msm_dump_len++] =
                hex[(value >> (i * 4)) & 0xfu];
        }
    }
}

static void dump_hex64(uint64_t value) {
    dump_hex((uint32_t)(value >> 32), 8);
    dump_hex((uint32_t)value, 8);
}

#define MSM_MAX_FENCES 256u
#define MSM_METADATA_MAX 128u

#define MSM_ERR_INVAL 22
#define MSM_ERR_NOMEM 12
#define MSM_ERR_BUSY 16
#define MSM_ERR_NODEV 19
#define MSM_ERR_ENODATA 61
#define MSM_ERR_NOTSUP 95
#define MSM_ERR_TIMEDOUT 110

typedef struct {
    gpu_bo_handle_t gpu_bo;
    unsigned long long phys;
    unsigned long long gpu_va;
    unsigned int size;
    unsigned int flags;
    void *va;
    unsigned char metadata[MSM_METADATA_MAX];
    unsigned int metadata_size;
} msm_bo_t;

typedef struct {
    bool used;
    bool done;
    uint32_t id;
    gpu_fence_t handle;
} msm_fence_t;

typedef struct {
    int gpu_dev;
    uint32_t next_fence_id;
    msm_fence_t fences[MSM_MAX_FENCES];
    unsigned int submit_count;
    int last_submit_rc;
    unsigned int last_nr_cmds;
    unsigned int last_nr_bos;
    unsigned int last_cmd_bytes;
    uint32_t last_fence_id;
    int last_wait_rc;
    unsigned int last_wait_timeout_ms;
    int last_fence_poll_before;
    int last_fence_poll_after;
} msm_file_t;

static int msm_err(int rc) {
    switch (rc) {
    case 0:
        return 0;
    case -6:
        return -MSM_ERR_NODEV;
    case -11:
        return -MSM_ERR_TIMEDOUT;
    case -12:
        return -MSM_ERR_NOMEM;
    case -16:
        return -MSM_ERR_BUSY;
    case -22:
        return -MSM_ERR_INVAL;
    case -95:
        return -MSM_ERR_NOTSUP;
    default:
        return rc < 0 ? rc : -5;
    }
}

static msm_file_t *msm_ctx(oa_drm_file_t *file) {
    return (msm_file_t *)oa_drm_file_private(file);
}

static msm_bo_t *msm_bo_get(oa_drm_file_t *file, uint32_t handle) {
    return (msm_bo_t *)oa_drm_handle_get(file, handle);
}

static msm_bo_t *msm_dump_find_bo(oa_drm_file_t *file,
                                  const struct oa_drm_msm_gem_submit *req,
                                  const struct oa_drm_msm_gem_submit_bo *bos,
                                  uint64_t addr, uint32_t bytes) {
    for (uint32_t i = 0; i < req->nr_bos; i++) {
        msm_bo_t *bo = msm_bo_get(file, bos[i].handle);
        if (!bo || !bo->va || addr < bo->gpu_va ||
            addr + bytes > bo->gpu_va + bo->size) {
            continue;
        }
        return bo;
    }
    return 0;
}

static void msm_dump_va(oa_drm_file_t *file,
                        const struct oa_drm_msm_gem_submit *req,
                        const struct oa_drm_msm_gem_submit_bo *bos,
                        uint64_t addr, uint32_t bytes, unsigned int depth,
                        int scan_pm4);

static void msm_dump_scan_ibs(oa_drm_file_t *file,
                              const struct oa_drm_msm_gem_submit *req,
                              const struct oa_drm_msm_gem_submit_bo *bos,
                              const uint8_t *data, uint32_t bytes,
                              unsigned int depth) {
    uint32_t ndw = bytes / 4u;
    uint32_t i = 0;
    while (i < ndw && oa_drm_msm_dump_len + 256 < sizeof(oa_drm_msm_dump_buf)) {
        uint32_t w = 0;
        memcpy(&w, data + i * 4u, 4);
        unsigned int type = (w >> 28) & 0xfu;
        if (type == 7u) {
            uint32_t cnt = w & 0x3fffu;
            uint32_t op = (w >> 16) & 0x7fu;
            if (op == 0x3fu && cnt == 3u && i + 4u <= ndw) {
                uint32_t lo = 0, hi = 0, dwords = 0;
                memcpy(&lo, data + (i + 1u) * 4u, 4);
                memcpy(&hi, data + (i + 2u) * 4u, 4);
                memcpy(&dwords, data + (i + 3u) * 4u, 4);
                uint64_t sub = (uint64_t)lo | ((uint64_t)hi << 32);
                if (depth < 4u && dwords > 0 && dwords <= 4096u) {
                    msm_dump_va(file, req, bos, sub, dwords * 4u, depth + 1u,
                                1);
                }
            } else if (op == 0x43u && cnt >= 3u && i + 1u + cnt <= ndw) {
                for (uint32_t g = 0; g + 2u < cnt; g += 3u) {
                    uint32_t h = 0, lo = 0, hi = 0;
                    memcpy(&h, data + (i + 1u + g) * 4u, 4);
                    memcpy(&lo, data + (i + 2u + g) * 4u, 4);
                    memcpy(&hi, data + (i + 3u + g) * 4u, 4);
                    uint32_t count = h & 0xffffu;
                    uint32_t disable = (h >> 17) & 1u;
                    uint64_t sub = (uint64_t)lo | ((uint64_t)hi << 32);
                    if (!disable && count > 0 && count <= 1024u &&
                        depth < 4u) {
                        msm_dump_va(file, req, bos, sub, count * 4u,
                                    depth + 1u, 1);
                    }
                }
            } else if ((op == 0x32u || op == 0x34u || op == 0x36u) &&
                       cnt >= 3u && i + 1u + cnt <= ndw) {
                uint32_t cfg = 0, lo = 0, hi = 0;
                memcpy(&cfg, data + (i + 1u) * 4u, 4);
                memcpy(&lo, data + (i + 2u) * 4u, 4);
                memcpy(&hi, data + (i + 3u) * 4u, 4);
                uint32_t state_type = (cfg >> 14) & 3u;
                uint32_t state_src = (cfg >> 16) & 3u;
                uint32_t num_unit = (cfg >> 22) & 0x3ffu;
                uint64_t sub = (uint64_t)lo | ((uint64_t)hi << 32);
                if (state_src == 2u &&
                    (state_type == 0u || state_type == 1u) &&
                    num_unit > 0 && depth < 4u) {
                    uint32_t dwords = num_unit * (state_type == 0u ? 32u : 4u);
                    if (dwords > 1024u) {
                        dwords = 1024u;
                    }
                    msm_dump_va(file, req, bos, sub, dwords * 4u,
                                depth + 1u, 0);
                }
            }
            i += 1u + cnt;
        } else if (type == 4u) {
            uint32_t cnt = w & 0x7fu;
            i += 1u + cnt;
        } else if (type == 0u) {
            i += 1u + ((w >> 16) & 0x3fffu);
        } else {
            i++;
        }
    }
}

static void msm_dump_va(oa_drm_file_t *file,
                        const struct oa_drm_msm_gem_submit *req,
                        const struct oa_drm_msm_gem_submit_bo *bos,
                        uint64_t addr, uint32_t bytes, unsigned int depth,
                        int scan_pm4) {
    if (oa_drm_msm_dump_len + 512 >= sizeof(oa_drm_msm_dump_buf)) {
        return;
    }
    msm_bo_t *bo = msm_dump_find_bo(file, req, bos, addr, bytes);
    if (!bo) {
        dump_puts("subib MISSING addr=");
        dump_hex64(addr);
        dump_puts(" bytes=");
        dump_hex(bytes, 6);
        dump_puts("\n");
        return;
    }
    uint32_t rel = (uint32_t)(addr - bo->gpu_va);
    dump_puts("subib addr=");
    dump_hex64(addr);
    dump_puts(" bytes=");
    dump_hex(bytes, 6);
    dump_puts(" bo_va=");
    dump_hex64(bo->gpu_va);
    dump_puts(" rel=");
    dump_hex(rel, 6);
    dump_puts("\n");
    const uint8_t *data = (const uint8_t *)bo->va + rel;
    for (uint32_t off = 0;
         off < bytes && oa_drm_msm_dump_len + 16 < sizeof(oa_drm_msm_dump_buf);
         off += 4) {
        uint32_t word = 0;
        if (off + 4 <= bytes) {
            memcpy(&word, data + off, 4);
        }
        dump_hex(off, 5);
        dump_puts(": ");
        dump_hex(word, 8);
        dump_puts("\n");
    }
    if (scan_pm4) {
        msm_dump_scan_ibs(file, req, bos, data, bytes, depth);
    }
}

static void msm_dump_submit(oa_drm_file_t *file, msm_file_t *ctx,
                            const struct oa_drm_msm_gem_submit *req,
                            const struct oa_drm_msm_gem_submit_bo *bos,
                            const struct oa_drm_msm_gem_submit_cmd *cmds) {
    oa_drm_msm_dump_len = 0;
    dump_puts("submit ");
    dump_hex(ctx->submit_count, 4);
    dump_puts(" cmds ");
    dump_hex(req->nr_cmds, 4);
    dump_puts(" bos ");
    dump_hex(req->nr_bos, 4);
    dump_puts("\n");
    for (uint32_t i = 0; i < req->nr_bos && oa_drm_msm_dump_len < 16000; i++) {
        msm_bo_t *bo = msm_bo_get(file, bos[i].handle);
        dump_puts("bo[");
        dump_hex(i, 3);
        dump_puts("] h=");
        dump_hex(bos[i].handle, 4);
        dump_puts(" flags=");
        dump_hex(bos[i].flags, 4);
        dump_puts(" va=");
        dump_hex64(bo ? bo->gpu_va : 0);
        dump_puts(" size=");
        dump_hex(bo ? bo->size : 0, 6);
        dump_puts("\n");
    }
    for (uint32_t i = 0; i < req->nr_cmds && oa_drm_msm_dump_len < 32000; i++) {
        const struct oa_drm_msm_gem_submit_cmd *c = &cmds[i];
        dump_puts("cmd[");
        dump_hex(i, 3);
        dump_puts("] type=");
        dump_hex(c->type, 4);
        dump_puts(" idx=");
        dump_hex(c->submit_idx, 4);
        dump_puts(" off=");
        dump_hex(c->submit_offset, 6);
        dump_puts(" size=");
        dump_hex(c->size, 6);
        dump_puts("\n");
        msm_bo_t *bo = c->submit_idx < req->nr_bos
                           ? msm_bo_get(file, bos[c->submit_idx].handle)
                           : 0;
        if (!bo || !bo->va || c->submit_offset >= bo->size) {
            continue;
        }
        uint32_t avail = bo->size - c->submit_offset;
        uint32_t bytes = c->size < avail ? c->size : avail;
        const uint8_t *data = (const uint8_t *)bo->va + c->submit_offset;
        for (uint32_t off = 0;
             off < bytes && oa_drm_msm_dump_len + 16 < 32000; off += 4) {
            uint32_t word = 0;
            if (off + 4 <= bytes) {
                memcpy(&word, data + off, 4);
            }
            dump_hex(off, 5);
            dump_puts(": ");
            dump_hex(word, 8);
            dump_puts("\n");
        }
        if (c->type == OA_DRM_MSM_SUBMIT_CMD_BUF) {
            msm_dump_scan_ibs(file, req, bos, data, bytes, 0);
        }
    }
}

static unsigned int msm_timeout_ms(const struct oa_drm_msm_timespec *t) {
    if (!t || (t->tv_sec == 0 && t->tv_nsec == 0)) {
        return 0;
    }
    long long now = mk_monotonic_ms();
    long long abs_ms = t->tv_sec * 1000ll + t->tv_nsec / 1000000ll;
    long long remain = abs_ms - now;
    if (remain <= 0) {
        return 0;
    }
    if (remain > 0xffffffffll) {
        return 0xffffffffu;
    }
    return (unsigned int)remain;
}

static void msm_bo_release(void *owner, void *object) {
    oa_drm_file_t *file = (oa_drm_file_t *)owner;
    msm_bo_t *bo = (msm_bo_t *)object;
    msm_file_t *ctx = msm_ctx(file);
    if (!bo) {
        return;
    }
    if (ctx) {
        (void)gpu_low_bo_destroy(ctx->gpu_dev, bo->gpu_bo);
    }
    if (bo->va && bo->size) {
        (void)mk_unmap_phys((unsigned long)(uintptr_t)bo->va, bo->size);
    }
    free(bo);
}

static void msm_fences_destroy(msm_file_t *ctx) {
    if (!ctx) {
        return;
    }
    for (unsigned int i = 0; i < MSM_MAX_FENCES; i++) {
        if (ctx->fences[i].used &&
            ctx->fences[i].handle != GPU_FENCE_INVALID) {
            (void)gpu_low_fence_destroy(ctx->gpu_dev,
                                        ctx->fences[i].handle);
            ctx->fences[i].handle = GPU_FENCE_INVALID;
        }
    }
}

static int msm_open(oa_drm_file_t *file) {
    int dev = gpu_open("gpu0");
    if (dev < 0) {
        return msm_err(dev);
    }
    msm_file_t *ctx = (msm_file_t *)calloc(1, sizeof(*ctx));
    if (!ctx) {
        (void)gpu_close(dev);
        return -MSM_ERR_NOMEM;
    }
    ctx->gpu_dev = dev;
    ctx->next_fence_id = 1;
    for (unsigned int i = 0; i < MSM_MAX_FENCES; i++) {
        ctx->fences[i].handle = GPU_FENCE_INVALID;
    }
    oa_drm_file_set_private(file, ctx);
    return 0;
}

static void msm_close(oa_drm_file_t *file) {
    msm_file_t *ctx = msm_ctx(file);
    if (!ctx) {
        return;
    }
    msm_fences_destroy(ctx);
    (void)gpu_close(ctx->gpu_dev);
    free(ctx);
    oa_drm_file_set_private(file, 0);
}

static int msm_get_param(msm_file_t *ctx, struct oa_drm_msm_param *req) {
    if (!req || req->len != 0) {
        return -MSM_ERR_INVAL;
    }
    unsigned long long value = 0;
    int rc = 0;
    switch (req->param) {
    case 0x100:
        value = (uint64_t)ctx->submit_count |
                ((uint64_t)(uint32_t)ctx->last_submit_rc << 32);
        req->value = value;
        return 0;
    case 0x101:
        value = (uint64_t)(ctx->last_nr_cmds & 0xffu) |
                ((uint64_t)(ctx->last_nr_bos & 0xffu) << 8) |
                ((uint64_t)ctx->last_cmd_bytes << 32);
        req->value = value;
        return 0;
    case 0x102:
        value = (uint64_t)(uint32_t)ctx->last_wait_rc |
                ((uint64_t)ctx->last_wait_timeout_ms << 32);
        req->value = value;
        return 0;
    case 0x103:
        value = (uint64_t)(uint32_t)ctx->last_fence_poll_before |
                ((uint64_t)(uint32_t)ctx->last_fence_poll_after << 32);
        req->value = value;
        return 0;
    case 0x104: {
        gpu_low_status_t st;
        memset(&st, 0, sizeof(st));
        if (gpu_low_status(ctx->gpu_dev, &st) == 0) {
            value = (uint64_t)st.last_error |
                    ((uint64_t)st.fault_count << 32);
        }
        req->value = value;
        return 0;
    }
    case 0x105:
        value = (uint64_t)ctx->last_fence_id;
        req->value = value;
        return 0;
    case 0x110 ... 0x14f:
        rc = gpu_low_get_param(ctx->gpu_dev,
                               GPU_LOW_PARAM_DEBUG_BASE +
                                   (req->param - 0x110),
                               &value);
        if (rc != 0) {
            return msm_err(rc);
        }
        req->value = value;
        return 0;
    case OA_DRM_MSM_PARAM_GPU_ID:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_GPU_ID, &value);
        break;
    case OA_DRM_MSM_PARAM_GMEM_SIZE:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_GMEM_SIZE,
                               &value);
        break;
    case OA_DRM_MSM_PARAM_CHIP_ID:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_CHIP_ID, &value);
        break;
    case OA_DRM_MSM_PARAM_MAX_FREQ:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_MAX_FREQ, &value);
        break;
    case OA_DRM_MSM_PARAM_TIMESTAMP:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_TIMESTAMP, &value);
        break;
    case OA_DRM_MSM_PARAM_GMEM_BASE:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_GMEM_BASE, &value);
        break;
    case OA_DRM_MSM_PARAM_PRIORITIES:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_NR_PRIORITIES,
                               &value);
        break;
    case OA_DRM_MSM_PARAM_FAULTS:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_FAULTS, &value);
        break;
    case OA_DRM_MSM_PARAM_SUSPENDS:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_SUSPENDS, &value);
        break;
    case OA_DRM_MSM_PARAM_VA_SIZE:
        rc = gpu_low_get_param(ctx->gpu_dev, GPU_LOW_PARAM_VA_SIZE, &value);
        break;
    case OA_DRM_MSM_PARAM_PP_PGTABLE:
    case OA_DRM_MSM_PARAM_VA_START:
    case OA_DRM_MSM_PARAM_RAYTRACING:
    case OA_DRM_MSM_PARAM_HAS_PRR:
        value = 0;
        break;
    case OA_DRM_MSM_PARAM_HIGHEST_BANK_BIT:
        value = 16;
        break;
    case OA_DRM_MSM_PARAM_UBWC_SWIZZLE:
        value = 6;
        break;
    case OA_DRM_MSM_PARAM_MACROTILE_MODE:
        value = 1;
        break;
    case OA_DRM_MSM_PARAM_UCHE_TRAP_BASE:
        value = 0x0001fffffffff000ull;
        break;
    default:
        return -MSM_ERR_NOTSUP;
    }
    if (rc != 0) {
        return msm_err(rc);
    }
    req->value = value;
    return 0;
}

static int msm_set_param(struct oa_drm_msm_param *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    switch (req->param) {
    case OA_DRM_MSM_PARAM_SYSPROF:
    case OA_DRM_MSM_PARAM_COMM:
    case OA_DRM_MSM_PARAM_CMDLINE:
        return 0;
    default:
        return -MSM_ERR_NOTSUP;
    }
}

static int msm_gem_new(oa_drm_file_t *file, msm_file_t *ctx,
                       struct oa_drm_msm_gem_new *req) {
    if (!req || req->size == 0) {
        return -MSM_ERR_INVAL;
    }
    unsigned long long size = (req->size + 4095ull) & ~4095ull;
    if (size < req->size || size > GPU_LOW_MAX_BO_BYTES) {
        return -MSM_ERR_NOMEM;
    }
    long va = mk_dma_alloc((unsigned long)size, 4096UL);
    if (va <= 0) {
        return -MSM_ERR_NOMEM;
    }
    long pa = mk_phys((const void *)(uintptr_t)va);
    if (pa <= 0) {
        (void)mk_unmap_phys((unsigned long)va, (unsigned long)size);
        return -MSM_ERR_NOMEM;
    }
    gpu_bo_desc_t desc;
    memset(&desc, 0, sizeof(desc));
    desc.phys = (unsigned long long)pa;
    desc.size = (unsigned int)size;
    desc.flags = GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE;
    if (req->flags & OA_DRM_MSM_BO_SCANOUT) {
        desc.flags |= GPU_BO_FLAG_SCANOUT;
    }
    if (req->flags & OA_DRM_MSM_BO_GPU_READONLY) {
        desc.flags |= GPU_BO_FLAG_GPU_READONLY;
    }
    if (req->flags & OA_DRM_MSM_BO_CACHED_COHERENT) {
        desc.flags |= GPU_BO_FLAG_COHERENT;
    }
    gpu_bo_handle_t gpu_bo = GPU_BO_INVALID;
    int rc = gpu_low_bo_import(ctx->gpu_dev, &desc, &gpu_bo);
    if (rc != 0) {
        (void)mk_unmap_phys((unsigned long)va, (unsigned long)size);
        return msm_err(rc);
    }
    unsigned long long gpu_va = 0;
    rc = gpu_low_bo_gpuva(ctx->gpu_dev, gpu_bo, &gpu_va);
    if (rc != 0) {
        (void)gpu_low_bo_destroy(ctx->gpu_dev, gpu_bo);
        (void)mk_unmap_phys((unsigned long)va, (unsigned long)size);
        return msm_err(rc);
    }
    msm_bo_t *bo = (msm_bo_t *)calloc(1, sizeof(*bo));
    if (!bo) {
        (void)gpu_low_bo_destroy(ctx->gpu_dev, gpu_bo);
        (void)mk_unmap_phys((unsigned long)va, (unsigned long)size);
        return -MSM_ERR_NOMEM;
    }
    bo->gpu_bo = gpu_bo;
    bo->phys = (unsigned long long)pa;
    bo->gpu_va = gpu_va;
    bo->size = (unsigned int)size;
    bo->flags = req->flags;
    bo->va = (void *)(uintptr_t)va;
    uint32_t handle = oa_drm_handle_add(file, bo, msm_bo_release, file);
    if (handle == 0) {
        msm_bo_release(file, bo);
        return -MSM_ERR_NOMEM;
    }
    req->handle = handle;
    return 0;
}

static int msm_gem_info(oa_drm_file_t *file, struct oa_drm_msm_gem_info *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    msm_bo_t *bo = msm_bo_get(file, req->handle);
    if (!bo) {
        return -MSM_ERR_INVAL;
    }
    switch (req->info) {
    case OA_DRM_MSM_INFO_GET_OFFSET: {
        uint64_t offset = oa_drm_mmap_offset_create(file, req->handle);
        if (!offset) {
            return -MSM_ERR_INVAL;
        }
        req->value = offset;
        return 0;
    }
    case OA_DRM_MSM_INFO_GET_IOVA:
        req->value = bo->gpu_va;
        return 0;
    case OA_DRM_MSM_INFO_GET_FLAGS:
        req->value = bo->flags;
        return 0;
    case OA_DRM_MSM_INFO_SET_NAME:
        return 0;
    case OA_DRM_MSM_INFO_SET_METADATA:
        if (req->len > MSM_METADATA_MAX) {
            return -MSM_ERR_INVAL;
        }
        if (req->len && req->value) {
            memcpy(bo->metadata, (const void *)(uintptr_t)req->value,
                   req->len);
        }
        bo->metadata_size = req->len;
        return 0;
    case OA_DRM_MSM_INFO_GET_METADATA:
        if (bo->metadata_size == 0) {
            req->len = 0;
            return -MSM_ERR_ENODATA;
        }
        if (req->len < bo->metadata_size || !req->value) {
            req->len = bo->metadata_size;
            return -MSM_ERR_ENODATA;
        }
        memcpy((void *)(uintptr_t)req->value, bo->metadata,
               bo->metadata_size);
        req->len = bo->metadata_size;
        return 0;
    default:
        return -MSM_ERR_NOTSUP;
    }
}

static int msm_gem_cpu_prep(oa_drm_file_t *file, msm_file_t *ctx,
                            struct oa_drm_msm_gem_cpu_prep *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    msm_bo_t *bo = msm_bo_get(file, req->handle);
    if (!bo) {
        return -MSM_ERR_INVAL;
    }
    unsigned int op = 0;
    if (req->op & OA_DRM_MSM_PREP_READ) {
        op |= GPU_BO_PREP_READ;
    }
    if (req->op & OA_DRM_MSM_PREP_WRITE) {
        op |= GPU_BO_PREP_WRITE;
    }
    if (req->op & OA_DRM_MSM_PREP_NOSYNC) {
        op |= GPU_BO_PREP_NOSYNC;
    }
    return msm_err(gpu_low_bo_cpu_prep(ctx->gpu_dev, bo->gpu_bo, op,
                                       msm_timeout_ms(&req->timeout)));
}

static int msm_gem_cpu_fini(oa_drm_file_t *file, msm_file_t *ctx,
                            struct oa_drm_msm_gem_cpu_fini *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    msm_bo_t *bo = msm_bo_get(file, req->handle);
    if (!bo) {
        return -MSM_ERR_INVAL;
    }
    return msm_err(gpu_low_bo_cpu_finish(ctx->gpu_dev, bo->gpu_bo,
                                         GPU_BO_PREP_READ));
}

static int msm_gem_madvise(oa_drm_file_t *file,
                           struct oa_drm_msm_gem_madvise *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    msm_bo_t *bo = msm_bo_get(file, req->handle);
    if (!bo) {
        return -MSM_ERR_INVAL;
    }
    req->retained = req->madv == OA_DRM_MSM_MADV_WILLNEED ? 1u : 0u;
    return 0;
}

static void msm_fences_reap(msm_file_t *ctx) {
    for (unsigned int i = 0; i < MSM_MAX_FENCES; i++) {
        msm_fence_t *f = &ctx->fences[i];
        if (!f->used || f->done) {
            continue;
        }
        if (f->handle == GPU_FENCE_INVALID) {
            f->done = true;
            continue;
        }
        if (gpu_low_fence_poll(ctx->gpu_dev, f->handle) == 1) {
            (void)gpu_low_fence_destroy(ctx->gpu_dev, f->handle);
            f->handle = GPU_FENCE_INVALID;
            f->done = true;
        }
    }
}

static msm_fence_t *msm_fence_alloc(msm_file_t *ctx, gpu_fence_t handle,
                                    uint32_t *out_id) {
    for (unsigned int i = 0; i < MSM_MAX_FENCES; i++) {
        msm_fence_t *f = &ctx->fences[i];
        if (f->used && !f->done) {
            continue;
        }
        if (f->used && f->handle != GPU_FENCE_INVALID) {
            (void)gpu_low_fence_destroy(ctx->gpu_dev, f->handle);
        }
        uint32_t id = ctx->next_fence_id++;
        if (id == 0) {
            id = ctx->next_fence_id++;
        }
        memset(f, 0, sizeof(*f));
        f->used = true;
        f->id = id;
        f->handle = handle;
        *out_id = id;
        return f;
    }
    return 0;
}

static msm_fence_t *msm_fence_find(msm_file_t *ctx, uint32_t id) {
    if (id == 0) {
        return 0;
    }
    for (unsigned int i = 0; i < MSM_MAX_FENCES; i++) {
        if (ctx->fences[i].used && ctx->fences[i].id == id) {
            return &ctx->fences[i];
        }
    }
    return 0;
}

static int msm_gem_submit_impl(oa_drm_file_t *file, msm_file_t *ctx,
                               struct oa_drm_msm_gem_submit *req) {
    if (!req || req->nr_bos == 0 || req->nr_cmds == 0 ||
        req->nr_bos > GPU_LOW_MAX_JOB_BOS ||
        req->nr_cmds > GPU_LOW_MAX_JOB_CMDS) {
        return -MSM_ERR_INVAL;
    }
    if ((req->flags &
         ~(OA_DRM_MSM_SUBMIT_FLAGS_MASK | OA_DRM_MSM_PIPE_ID_MASK)) != 0) {
        return -MSM_ERR_INVAL;
    }
    if (req->flags & (OA_DRM_MSM_SUBMIT_FENCE_FD_IN |
                      OA_DRM_MSM_SUBMIT_FENCE_FD_OUT |
                      OA_DRM_MSM_SUBMIT_SYNCOBJ_IN |
                      OA_DRM_MSM_SUBMIT_SYNCOBJ_OUT |
                      OA_DRM_MSM_SUBMIT_SUDO |
                      OA_DRM_MSM_SUBMIT_FENCE_SN_IN)) {
        return -MSM_ERR_NOTSUP;
    }
    const struct oa_drm_msm_gem_submit_bo *bos =
        (const struct oa_drm_msm_gem_submit_bo *)(uintptr_t)req->bos;
    const struct oa_drm_msm_gem_submit_cmd *cmds =
        (const struct oa_drm_msm_gem_submit_cmd *)(uintptr_t)req->cmds;
    if (!bos || !cmds) {
        return -MSM_ERR_INVAL;
    }
    unsigned int pipe_id = req->flags & OA_DRM_MSM_PIPE_ID_MASK;
    unsigned int engine = GPU_LOW_ENGINE_RENDER;
    if (pipe_id == OA_DRM_MSM_PIPE_2D0 || pipe_id == OA_DRM_MSM_PIPE_2D1) {
        engine = GPU_LOW_ENGINE_TRANSFER;
    } else if (pipe_id != OA_DRM_MSM_PIPE_3D0 && pipe_id != 0) {
        return -MSM_ERR_INVAL;
    }
    gpu_job_builder_t job = GPU_JOB_INVALID;
    int rc = gpu_low_job_begin(ctx->gpu_dev, engine, 0, GPU_FENCE_INVALID,
                               &job);
    if (rc != 0) {
        return msm_err(rc);
    }
    int added_cmd = 0;
    for (uint32_t i = 0; i < req->nr_cmds; i++) {
        const struct oa_drm_msm_gem_submit_cmd *c = &cmds[i];
        if (c->type == OA_DRM_MSM_SUBMIT_CMD_IB_TARGET_BUF ||
            c->type == OA_DRM_MSM_SUBMIT_CMD_CTX_RESTORE_BUF) {
            continue;
        }
        if (c->type != OA_DRM_MSM_SUBMIT_CMD_BUF || c->nr_relocs != 0 ||
            c->submit_idx >= req->nr_bos || c->size == 0 ||
            (c->size & 3u) != 0 || (c->submit_offset & 3u) != 0) {
            (void)gpu_low_job_abort(ctx->gpu_dev, job);
            return c->nr_relocs != 0 ? -MSM_ERR_NOTSUP : -MSM_ERR_INVAL;
        }
        msm_bo_t *bo = msm_bo_get(file, bos[c->submit_idx].handle);
        if (!bo ||
            (unsigned long long)c->submit_offset + c->size > bo->size) {
            (void)gpu_low_job_abort(ctx->gpu_dev, job);
            return -MSM_ERR_INVAL;
        }
        rc = gpu_low_job_add_cmd(ctx->gpu_dev, job, bo->gpu_bo,
                                 c->submit_offset, c->size);
        if (rc != 0) {
            (void)gpu_low_job_abort(ctx->gpu_dev, job);
            return msm_err(rc);
        }
        added_cmd++;
    }
    if (added_cmd == 0) {
        (void)gpu_low_job_abort(ctx->gpu_dev, job);
        return -MSM_ERR_INVAL;
    }
    for (uint32_t i = 0; i < req->nr_bos; i++) {
        msm_bo_t *bo = msm_bo_get(file, bos[i].handle);
        if (!bo) {
            (void)gpu_low_job_abort(ctx->gpu_dev, job);
            return -MSM_ERR_INVAL;
        }
        unsigned int flags = 0;
        if (bos[i].flags & OA_DRM_MSM_SUBMIT_BO_READ) {
            flags |= GPU_BO_FLAG_READ;
        }
        if (bos[i].flags & OA_DRM_MSM_SUBMIT_BO_WRITE) {
            flags |= GPU_BO_FLAG_WRITE;
        }
        rc = gpu_low_job_add_bo(ctx->gpu_dev, job, bo->gpu_bo, flags);
        if (rc != 0) {
            (void)gpu_low_job_abort(ctx->gpu_dev, job);
            return msm_err(rc);
        }
        ((struct oa_drm_msm_gem_submit_bo *)(uintptr_t)req->bos)[i]
            .presumed = bo->gpu_va;
    }
    msm_fences_reap(ctx);
    gpu_fence_t fence = GPU_FENCE_INVALID;
    rc = gpu_low_job_commit(ctx->gpu_dev, job, &fence);
    if (rc != 0) {
        (void)gpu_low_job_abort(ctx->gpu_dev, job);
        return msm_err(rc);
    }
    uint32_t fence_id = 0;
    if (!msm_fence_alloc(ctx, fence, &fence_id)) {
        (void)gpu_low_fence_destroy(ctx->gpu_dev, fence);
        return -MSM_ERR_BUSY;
    }
    ctx->last_fence_id = fence_id;
    req->fence = fence_id;
    req->fence_fd = -1;
    msm_dump_submit(file, ctx, req, bos, cmds);
    return 0;
}

static int msm_gem_submit(oa_drm_file_t *file, msm_file_t *ctx,
                          struct oa_drm_msm_gem_submit *req) {
    ctx->submit_count++;
    if (req) {
        ctx->last_nr_cmds = req->nr_cmds;
        ctx->last_nr_bos = req->nr_bos;
        ctx->last_cmd_bytes = 0;
        const struct oa_drm_msm_gem_submit_cmd *cmds =
            (const struct oa_drm_msm_gem_submit_cmd *)(uintptr_t)req->cmds;
        if (cmds) {
            for (uint32_t i = 0; i < req->nr_cmds; i++) {
                ctx->last_cmd_bytes += cmds[i].size;
            }
        }
    }
    int rc = msm_gem_submit_impl(file, ctx, req);
    ctx->last_submit_rc = rc;
    return rc;
}

static int msm_wait_fence(msm_file_t *ctx,
                          struct oa_drm_msm_wait_fence *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    msm_fence_t *f = msm_fence_find(ctx, req->fence);
    if (!f) {
        /* Reaped completed fence IDs are no longer in the active table. */
        return req->fence != 0 && req->fence < ctx->next_fence_id
                   ? 0
                   : -MSM_ERR_INVAL;
    }
    if (f->done) {
        return 0;
    }
    msm_fence_t *last = msm_fence_find(ctx, ctx->last_fence_id);
    if (last && !last->done) {
        ctx->last_fence_poll_before =
            gpu_low_fence_poll(ctx->gpu_dev, last->handle);
    }
    ctx->last_wait_timeout_ms = msm_timeout_ms(&req->timeout);
    int rc = gpu_low_fence_wait(ctx->gpu_dev, f->handle,
                                ctx->last_wait_timeout_ms);
    ctx->last_wait_rc = rc;
    if (last && !last->done) {
        ctx->last_fence_poll_after =
            gpu_low_fence_poll(ctx->gpu_dev, last->handle);
    }
    if (rc != 0) {
        return msm_err(rc);
    }
    (void)gpu_low_fence_destroy(ctx->gpu_dev, f->handle);
    f->handle = GPU_FENCE_INVALID;
    f->done = true;
    return 0;
}

static int msm_submitqueue_new(struct oa_drm_msm_submitqueue *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    if (req->flags & ~(OA_DRM_MSM_SUBMITQUEUE_ALLOW_PREEMPT |
                       OA_DRM_MSM_SUBMITQUEUE_VM_BIND)) {
        return -MSM_ERR_INVAL;
    }
    if (req->flags & OA_DRM_MSM_SUBMITQUEUE_VM_BIND) {
        return -MSM_ERR_NOTSUP;
    }
    req->id = 0;
    return 0;
}

static int msm_submitqueue_query(struct oa_drm_msm_submitqueue_query *req) {
    if (!req) {
        return -MSM_ERR_INVAL;
    }
    if (req->data && req->len >= sizeof(uint64_t)) {
        *(uint64_t *)(uintptr_t)req->data = 0;
    }
    return 0;
}

static int msm_map(oa_drm_file_t *file, uint32_t handle, void **addr,
                   uint64_t *size) {
    if (!addr || !size) {
        return -MSM_ERR_INVAL;
    }
    msm_bo_t *bo = msm_bo_get(file, handle);
    if (!bo) {
        return -MSM_ERR_INVAL;
    }
    *addr = bo->va;
    *size = bo->size;
    return 0;
}

static int msm_get_cap(oa_drm_file_t *file, uint64_t capability,
                       uint64_t *value) {
    (void)file;
    if (!value) {
        return -MSM_ERR_INVAL;
    }
    switch (capability) {
    case DRM_CAP_PRIME:
        /* Virtual GEM handles are shareable through the in-process DRI
         * image path; dmabuf fd export is not implemented here. */
        *value = DRM_PRIME_CAP_IMPORT | DRM_PRIME_CAP_EXPORT;
        return 0;
    default:
        *value = 0;
        return 0;
    }
}

static int msm_ioctl(oa_drm_file_t *file, unsigned long request, void *arg) {
    msm_file_t *ctx = msm_ctx(file);
    if (!ctx) {
        return -MSM_ERR_INVAL;
    }
    switch (request) {
    case OA_DRM_IOCTL_GEM_CLOSE: {
        struct oa_drm_gem_close *req = (struct oa_drm_gem_close *)arg;
        if (!req) {
            return -MSM_ERR_INVAL;
        }
        return msm_err(oa_drm_handle_remove(file, req->handle));
    }
    case OA_DRM_IOCTL_MSM_GET_PARAM:
        return msm_get_param(ctx, (struct oa_drm_msm_param *)arg);
    case OA_DRM_IOCTL_MSM_SET_PARAM:
        return msm_set_param((struct oa_drm_msm_param *)arg);
    case OA_DRM_IOCTL_MSM_GEM_NEW:
        return msm_gem_new(file, ctx, (struct oa_drm_msm_gem_new *)arg);
    case OA_DRM_IOCTL_MSM_GEM_INFO:
        return msm_gem_info(file, (struct oa_drm_msm_gem_info *)arg);
    case OA_DRM_IOCTL_MSM_GEM_CPU_PREP:
        return msm_gem_cpu_prep(file, ctx,
                                (struct oa_drm_msm_gem_cpu_prep *)arg);
    case OA_DRM_IOCTL_MSM_GEM_CPU_FINI:
        return msm_gem_cpu_fini(file, ctx,
                                (struct oa_drm_msm_gem_cpu_fini *)arg);
    case OA_DRM_IOCTL_MSM_GEM_SUBMIT:
        return msm_gem_submit(file, ctx,
                              (struct oa_drm_msm_gem_submit *)arg);
    case OA_DRM_IOCTL_MSM_WAIT_FENCE:
        return msm_wait_fence(ctx, (struct oa_drm_msm_wait_fence *)arg);
    case OA_DRM_IOCTL_MSM_GEM_MADVISE:
        return msm_gem_madvise(file, (struct oa_drm_msm_gem_madvise *)arg);
    case OA_DRM_IOCTL_MSM_SUBMITQUEUE_NEW:
        return msm_submitqueue_new((struct oa_drm_msm_submitqueue *)arg);
    case OA_DRM_IOCTL_MSM_SUBMITQUEUE_CLOSE:
        return arg ? 0 : -MSM_ERR_INVAL;
    case OA_DRM_IOCTL_MSM_SUBMITQUEUE_QUERY:
        return msm_submitqueue_query(
            (struct oa_drm_msm_submitqueue_query *)arg);
    default:
        return -MSM_ERR_NOTSUP;
    }
}

const oa_drm_adapter_t oa_drm_msm_adapter = {
    .name = "msm",
    .open = msm_open,
    .close = msm_close,
    .ioctl = msm_ioctl,
    .map = msm_map,
    .get_cap = msm_get_cap,
};
