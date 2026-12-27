/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * GPU interface test: exercises both public ABIs through the GPU service.
 *   - gpu.v1 high-level composition: caps / fill / copy / scale / blend / sync
 *   - gpu-low.v1 low-level: caps / bo_import / bo_gpuva / submit / fence / status
 * All test buffers are generic mk_dma_alloc() buffers whose physical address
 * is imported into the GPU surface/BO.
 */

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "fs.h"
#include "gpu.h"
#include "gpu_low.h"
#include "oa_drm.h"
#include "oa_drm_msm.h"
#include "xf86drm.h"
#include "libuser.h"
#include "mk.h"

typedef unsigned int u32;
typedef unsigned long long u64;

#define TEST_W 64U
#define TEST_H 64U
#define TEST_STRIDE (TEST_W * 4U)
#define TEST_BYTES (TEST_W * TEST_H * 4U)
#define LOW_TEST_SIZE 4096U
#define LOW_CP_MEM_WRITE 0x3du

static char g_log_buf[8192];
static unsigned long g_log_len;

static void log_line(const char *text) {
    mk_console_puts("[gpu-test] ");
    mk_console_puts(text);
    mk_console_puts("\n");
    static const char prefix[] = "[gpu-test] ";
    for (unsigned long i = 0; i + 1 < sizeof(prefix); i++) {
        if (g_log_len + 1 < sizeof(g_log_buf)) {
            g_log_buf[g_log_len++] = prefix[i];
        }
    }
    if (text) {
        while (*text && g_log_len + 1 < sizeof(g_log_buf)) {
            g_log_buf[g_log_len++] = *text++;
        }
    }
    if (g_log_len + 1 < sizeof(g_log_buf)) {
        g_log_buf[g_log_len++] = '\n';
    }
    g_log_buf[g_log_len] = 0;
}

static void flush_log(void) {
    if (g_log_len == 0) {
        return;
    }
    long fd = fs_open("/fat/GPU.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, g_log_buf, g_log_len);
        (void)fs_close(fd);
    }
}

static const char *ok_text(int ok) {
    return ok ? "ok" : "failed";
}

static int comp_commit(int dev, int rc) {
    return rc == 0 ? gpu_comp_sync(dev) : rc;
}

static u32 pm4_parity(u32 value) {
    u32 fold = 0;
    for (unsigned i = 0; i < 8u; i++) {
        fold ^= (value >> (i * 4u)) & 0xfu;
    }
    return (0x9669u >> fold) & 1u;
}

static u32 pm4_pkt7(u32 opcode, u32 count) {
    return 0x70000000u | (count & 0x3fffu) |
           (pm4_parity(count) << 15) | ((opcode & 0x7fu) << 16) |
           (pm4_parity(opcode) << 23);
}

static u32 *dma_alloc_page(unsigned long size, u64 *pa_out) {
    long va = mk_dma_alloc(size, 4096UL);
    if (va <= 0) {
        return 0;
    }
    long pa = mk_phys((const void *)(unsigned long)va);
    if (pa <= 0) {
        (void)mk_unmap_phys((unsigned long)va, size);
        return 0;
    }
    memset((void *)(unsigned long)va, 0, size);
    *pa_out = (u64)(unsigned long)pa;
    return (u32 *)(unsigned long)va;
}

static int comp_test(int dev) {
    char buf[192];
    int ok = 1;
    gpu_comp_caps_t caps;
    int rc = gpu_comp_caps(dev, &caps);
    if (rc != 0) {
        oa_snprintf(buf, sizeof(buf), "comp caps failed rc=%d", rc);
        log_line(buf);
        return -1;
    }
    oa_snprintf(buf, sizeof(buf),
                "comp caps flags=0x%x formats=0x%x align=%u max=%ux%u",
                caps.flags, caps.formats, caps.align, caps.max_width,
                caps.max_height);
    log_line(buf);

    u64 dst_pa = 0;
    u64 src_pa = 0;
    u32 *dst_mem = dma_alloc_page(TEST_BYTES, &dst_pa);
    u32 *src_mem = dma_alloc_page(TEST_BYTES, &src_pa);
    if (!dst_mem || !src_mem) {
        log_line("comp dma alloc failed");
        return -1;
    }
    gpu_surface_t dst = {
        .phys = dst_pa,
        .width = TEST_W,
        .height = TEST_H,
        .stride = TEST_STRIDE,
        .format = GPU_FMT_ARGB8888,
    };
    gpu_surface_t src = dst;
    src.phys = src_pa;
    gpu_rect_t full = {0, 0, TEST_W, TEST_H};
    gpu_rect_t half = {0, 0, TEST_W / 2u, TEST_H / 2u};

    u32 fill_color = 0x11223344u;
    rc = gpu_comp_fill(dev, &dst, &full, fill_color);
    rc = comp_commit(dev, rc);
    int pass = (rc == 0);
    for (u32 i = 0; pass && i < TEST_W * TEST_H; i++) {
        if (dst_mem[i] != fill_color) {
            pass = 0;
        }
    }
    oa_snprintf(buf, sizeof(buf), "comp fill %s rc=%d first=0x%08x px=%u",
                ok_text(pass), rc, dst_mem[0], TEST_W * TEST_H);
    log_line(buf);
    ok = ok && pass;

    gpu_rect_t sub = {9, 13, 15, 9};
    u32 sub_color = 0xffa1b2c3u;
    rc = gpu_comp_fill(dev, &dst, &sub, sub_color);
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 y = 0; pass && y < TEST_H; y++) {
        for (u32 x = 0; pass && x < TEST_W; x++) {
            u32 want = (x >= sub.x && x < sub.x + sub.width &&
                        y >= sub.y && y < sub.y + sub.height)
                           ? sub_color
                           : fill_color;
            if (dst_mem[y * TEST_W + x] != want) {
                pass = 0;
            }
        }
    }
    oa_snprintf(buf, sizeof(buf),
                "comp fill-subrect %s rc=%d at=%08x out=%08x",
                ok_text(pass), rc, dst_mem[sub.y * TEST_W + sub.x],
                dst_mem[0]);
    log_line(buf);
    ok = ok && pass;

    u32 copy_color = 0x55667788u;
    rc = gpu_comp_fill(dev, &src, &full, copy_color);
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &full, &dst, &full, 0);
    }
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 i = 0; pass && i < TEST_W * TEST_H; i++) {
        if (dst_mem[i] != copy_color) {
            pass = 0;
        }
    }
    oa_snprintf(buf, sizeof(buf), "comp copy %s rc=%d first=0x%08x",
                ok_text(pass), rc, dst_mem[0]);
    log_line(buf);
    ok = ok && pass;

    u32 patch_color = 0xff334455u;
    u32 dst_base = 0xff112233u;
    gpu_rect_t src_sub = {9, 7, 15, 9};
    gpu_rect_t dst_sub = {5, 11, 15, 9};
    rc = gpu_comp_fill(dev, &src, &src_sub, patch_color);
    if (rc == 0) {
        rc = gpu_comp_fill(dev, &dst, &full, dst_base);
    }
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &src_sub, &dst, &dst_sub, 0);
    }
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 y = 0; pass && y < TEST_H; y++) {
        for (u32 x = 0; pass && x < TEST_W; x++) {
            u32 want = (x >= dst_sub.x && x < dst_sub.x + dst_sub.width &&
                        y >= dst_sub.y && y < dst_sub.y + dst_sub.height)
                           ? patch_color
                           : dst_base;
            if (dst_mem[y * TEST_W + x] != want) {
                pass = 0;
            }
        }
    }
    oa_snprintf(buf, sizeof(buf),
                "comp blit-subrect %s rc=%d at=%08x out=%08x",
                ok_text(pass), rc, dst_mem[dst_sub.y * TEST_W + dst_sub.x],
                dst_mem[0]);
    log_line(buf);
    ok = ok && pass;

    u32 scale_color = 0x00a1b2c3u;
    rc = gpu_comp_fill(dev, &src, &half, scale_color);
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &half, &dst, &full, 0);
    }
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 i = 0; pass && i < TEST_W * TEST_H; i++) {
        if (dst_mem[i] != scale_color) {
            pass = 0;
        }
    }
    oa_snprintf(buf, sizeof(buf), "comp scale %s rc=%d first=0x%08x",
                ok_text(pass), rc, dst_mem[0]);
    log_line(buf);
    ok = ok && pass;

    rc = gpu_comp_fill(dev, &dst, &full, 0xff0000ffu);
    if (rc == 0) {
        rc = gpu_comp_fill(dev, &src, &full, 0x80ff0000u);
    }
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &full, &dst, &full, GPU_BLIT_ALPHA);
    }
    rc = comp_commit(dev, rc);
    u32 px = dst_mem[0];
    u32 r = (px >> 16) & 0xffu;
    u32 g = (px >> 8) & 0xffu;
    u32 b = px & 0xffu;
    u32 a = (px >> 24) & 0xffu;
    pass = rc == 0 && r + 2u >= 128u && r <= 130u && g <= 3u &&
           b + 2u >= 127u && b <= 129u && a >= 253u;
    oa_snprintf(buf, sizeof(buf), "comp blend %s rc=%d rgba=0x%08x",
                ok_text(pass), rc, px);
    log_line(buf);
    ok = ok && pass;

    rc = gpu_comp_fill(dev, &src, &full, 0xff101010u);
    rc = comp_commit(dev, rc);
    for (u32 y = 0; y < 8u; y++) {
        for (u32 x = 0; x < 16u; x++) {
            src_mem[(3u + y) * TEST_W + (4u + x)] =
                0xff000000u | (y << 8) | x;
        }
    }
    (void)mk_cache_flush((unsigned long)(uintptr_t)src_mem, TEST_BYTES);
    gpu_rect_t rsrc = {4, 3, 16, 8};

    gpu_rect_t rd180 = {20, 22, 16, 8};
    rc = gpu_comp_fill(dev, &dst, &full, 0xff000000u);
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &rsrc, &dst, &rd180,
                           GPU_BLIT_ROT180);
    }
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 y = 0; pass && y < TEST_H; y++) {
        for (u32 x = 0; pass && x < TEST_W; x++) {
            u32 want = 0xff000000u;
            if (x >= rd180.x && x < rd180.x + rd180.width &&
                y >= rd180.y && y < rd180.y + rd180.height) {
                u32 dx = x - rd180.x;
                u32 dy = y - rd180.y;
                want = src_mem[(3u + 7u - dy) * TEST_W + (4u + 15u - dx)];
            }
            if (dst_mem[y * TEST_W + x] != want) {
                pass = 0;
            }
        }
    }
    oa_snprintf(buf, sizeof(buf), "comp rot180 %s rc=%d", ok_text(pass), rc);
    log_line(buf);
    ok = ok && pass;

    gpu_rect_t rd90 = {25, 30, 8, 16};
    rc = gpu_comp_fill(dev, &dst, &full, 0xff000000u);
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &rsrc, &dst, &rd90,
                           GPU_BLIT_ROT90);
    }
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 y = 0; pass && y < TEST_H; y++) {
        for (u32 x = 0; pass && x < TEST_W; x++) {
            u32 want = 0xff000000u;
            if (x >= rd90.x && x < rd90.x + rd90.width &&
                y >= rd90.y && y < rd90.y + rd90.height) {
                u32 dx = x - rd90.x;
                u32 dy = y - rd90.y;
                want = src_mem[(3u + 7u - dx) * TEST_W + (4u + dy)];
            }
            if (dst_mem[y * TEST_W + x] != want) {
                pass = 0;
            }
        }
    }
    oa_snprintf(buf, sizeof(buf), "comp rot90 %s rc=%d", ok_text(pass), rc);
    log_line(buf);
    ok = ok && pass;

    rc = gpu_comp_fill(dev, &dst, &full, 0xff000000u);
    if (rc == 0) {
        rc = gpu_comp_blit(dev, &src, &rsrc, &dst, &rd90,
                           GPU_BLIT_ROT270);
    }
    rc = comp_commit(dev, rc);
    pass = (rc == 0);
    for (u32 y = 0; pass && y < TEST_H; y++) {
        for (u32 x = 0; pass && x < TEST_W; x++) {
            u32 want = 0xff000000u;
            if (x >= rd90.x && x < rd90.x + rd90.width &&
                y >= rd90.y && y < rd90.y + rd90.height) {
                u32 dx = x - rd90.x;
                u32 dy = y - rd90.y;
                want = src_mem[(3u + dx) * TEST_W + (4u + 15u - dy)];
            }
            if (dst_mem[y * TEST_W + x] != want) {
                pass = 0;
            }
        }
    }
    oa_snprintf(buf, sizeof(buf), "comp rot270 %s rc=%d", ok_text(pass), rc);
    log_line(buf);
    ok = ok && pass;

    rc = gpu_comp_sync(dev);
    pass = rc == 0;
    oa_snprintf(buf, sizeof(buf), "comp sync %s rc=%d", ok_text(pass), rc);
    log_line(buf);
    ok = ok && pass;

    (void)mk_unmap_phys((unsigned long)(uintptr_t)dst_mem, TEST_BYTES);
    (void)mk_unmap_phys((unsigned long)(uintptr_t)src_mem, TEST_BYTES);
    return ok ? 0 : -1;
}

static int large_test(int dev) {
    const u32 lw = 2560u, lh = 1600u, lstride = lw * 4u;
    const unsigned long lbytes = (unsigned long)lstride * lh;
    u64 src_pa = 0, dst_pa = 0;
    long src_va = mk_dma_alloc(lbytes, 4096UL);
    long dst_va = mk_dma_alloc(lbytes, 4096UL);
    if (src_va <= 0 || dst_va <= 0) {
        if (src_va > 0) (void)mk_unmap_phys((unsigned long)src_va, lbytes);
        if (dst_va > 0) (void)mk_unmap_phys((unsigned long)dst_va, lbytes);
        log_line("large dma alloc failed");
        return -1;
    }
    src_pa = (u64)(unsigned long)mk_phys((const void *)(unsigned long)src_va);
    dst_pa = (u64)(unsigned long)mk_phys((const void *)(unsigned long)dst_va);
    u32 *src = (u32 *)(unsigned long)src_va;
    u32 *dst = (u32 *)(unsigned long)dst_va;
    memset(src, 0, lbytes);
    memset(dst, 0, lbytes);
    gpu_surface_t ss = {src_pa, lw, lh, lstride, GPU_FMT_ARGB8888};
    gpu_surface_t ds = {dst_pa, lw, lh, lstride, GPU_FMT_ARGB8888};
    gpu_rect_t full = {0, 0, lw, lh};
    gpu_rect_t r1 = {1000, 600, 300, 500};
    gpu_rect_t r2 = {1100, 700, 200, 300};
    gpu_rect_t r3 = {1234, 567, 200, 300};
    const u32 sc = 0xff102030u, dc = 0xff010203u, c1 = 0xff445566u,
              c2 = 0xff778899u;
    int rc = gpu_comp_fill(dev, &ss, &full, sc);
    if (rc == 0) rc = gpu_comp_fill(dev, &ds, &full, dc);
    if (rc == 0) rc = gpu_comp_fill(dev, &ds, &r1, c1);
    if (rc == 0) rc = gpu_comp_fill(dev, &ss, &r2, c2);
    if (rc == 0) rc = gpu_comp_blit(dev, &ss, &r2, &ds, &r3, 0);
    rc = comp_commit(dev, rc);
    int pass = rc == 0;
    for (u32 y = 0; pass && y < lh; y++) {
        for (u32 x = 0; x < lw; x++) {
            u32 want = dc;
            if (x >= r1.x && x < r1.x + r1.width && y >= r1.y &&
                y < r1.y + r1.height) {
                want = c1;
            }
            if (x >= r3.x && x < r3.x + r3.width && y >= r3.y &&
                y < r3.y + r3.height) {
                want = c2;
            }
            if (dst[y * lw + x] != want) {
                pass = 0;
                break;
            }
        }
    }
    char buf[160];
    oa_snprintf(buf, sizeof(buf), "large %ux%u rect test %s rc=%d", lw, lh,
                ok_text(pass), rc);
    log_line(buf);
    (void)mk_unmap_phys((unsigned long)src_va, lbytes);
    (void)mk_unmap_phys((unsigned long)dst_va, lbytes);
    return pass ? 0 : -1;
}

static int bench_test(int dev) {
    const u32 bw = 2560u, bh = 1600u, bstride = bw * 4u;
    const unsigned long bbytes = (unsigned long)bstride * bh;
    long src_va = mk_dma_alloc(bbytes, 4096UL);
    long dst_va = mk_dma_alloc(bbytes, 4096UL);
    if (src_va <= 0 || dst_va <= 0) {
        if (src_va > 0) (void)mk_unmap_phys((unsigned long)src_va, bbytes);
        if (dst_va > 0) (void)mk_unmap_phys((unsigned long)dst_va, bbytes);
        log_line("bench dma alloc failed");
        return -1;
    }
    u64 src_pa = (u64)(unsigned long)mk_phys((const void *)(unsigned long)src_va);
    u64 dst_pa = (u64)(unsigned long)mk_phys((const void *)(unsigned long)dst_va);
    gpu_surface_t ss = {src_pa, bw, bh, bstride, GPU_FMT_ARGB8888};
    gpu_surface_t ds = {dst_pa, bw, bh, bstride, GPU_FMT_ARGB8888};
    gpu_rect_t full = {0, 0, bw, bh};
    gpu_rect_t win = {200, 200, 1200, 800};
    gpu_rect_t small = {0, 0, 64, 64};
    gpu_rect_t rot_dst = {0, 0, 800, 1200};
    char buf[192];
    int rc = 0;

    (void)gpu_comp_fill(dev, &ss, &full, 0xff203040u);
    (void)gpu_comp_fill(dev, &ds, &full, 0xff101010u);
    const int n = 20;
    long t0 = oa_clock_ms();
    for (int i = 0; i < n && rc == 0; i++)
        rc = gpu_comp_fill(dev, &ds, &win, 0xff12151au + (u32)i);
    rc = comp_commit(dev, rc);
    long t_fill = oa_clock_ms() - t0;

    t0 = oa_clock_ms();
    for (int i = 0; i < n && rc == 0; i++)
        rc = gpu_comp_blit(dev, &ss, &win, &ds, &win, 0);
    rc = comp_commit(dev, rc);
    long t_blit = oa_clock_ms() - t0;

    t0 = oa_clock_ms();
    for (int i = 0; i < n && rc == 0; i++)
        rc = gpu_comp_blit(dev, &ss, &win, &ds, &rot_dst, GPU_BLIT_ROT90);
    rc = comp_commit(dev, rc);
    long t_rot = oa_clock_ms() - t0;

    t0 = oa_clock_ms();
    for (int i = 0; i < n && rc == 0; i++)
        rc = gpu_comp_blit(dev, &ss, &small, &ds, &small, 0);
    rc = comp_commit(dev, rc);
    long t_small = oa_clock_ms() - t0;

    t0 = oa_clock_ms();
    for (int i = 0; i < n && rc == 0; i++)
        rc = gpu_comp_fill(dev, &ds, &full, 0xff202020u);
    rc = comp_commit(dev, rc);
    long t_full_fill = oa_clock_ms() - t0;

    t0 = oa_clock_ms();
    for (int i = 0; i < n && rc == 0; i++)
        rc = gpu_comp_blit(dev, &ss, &full, &ds, &full, 0);
    rc = comp_commit(dev, rc);
    long t_full_blit = oa_clock_ms() - t0;

    oa_snprintf(buf, sizeof(buf),
                "bench ms/op fill=%ld blit=%ld rot90=%ld small=%ld "
                "fullfill=%ld fullblit=%ld (x%d total us: %ld %ld %ld %ld %ld %ld) rc=%d",
                t_fill, t_blit, t_rot, t_small, t_full_fill, t_full_blit, n,
                t_fill * 1000 / n, t_blit * 1000 / n, t_rot * 1000 / n,
                t_small * 1000 / n, t_full_fill * 1000 / n,
                t_full_blit * 1000 / n, rc);
    log_line(buf);
    (void)mk_unmap_phys((unsigned long)src_va, bbytes);
    (void)mk_unmap_phys((unsigned long)dst_va, bbytes);
    return rc == 0 ? 0 : -1;
}

static int low_test(int dev) {
    char buf[192];
    gpu_low_caps_t caps;
    int rc = gpu_low_caps(dev, &caps);
    if (rc != 0) {
        oa_snprintf(buf, sizeof(buf), "low caps failed rc=%d", rc);
        log_line(buf);
        return -1;
    }
    oa_snprintf(buf, sizeof(buf),
                "low caps ver=%u engines=0x%x va_bits=%u max_bo=%u",
                caps.version, caps.engines, caps.va_bits, caps.max_bo_count);
    log_line(buf);

    u64 p_chip = 0;
    u64 p_gpu = 0;
    u64 p_gmem = 0;
    u64 p_va = 0;
    int param_rc = gpu_low_get_param(dev, GPU_LOW_PARAM_CHIP_ID, &p_chip);
    if (param_rc == 0) {
        param_rc = gpu_low_get_param(dev, GPU_LOW_PARAM_GPU_ID, &p_gpu);
    }
    if (param_rc == 0) {
        param_rc = gpu_low_get_param(dev, GPU_LOW_PARAM_GMEM_SIZE, &p_gmem);
    }
    if (param_rc == 0) {
        param_rc = gpu_low_get_param(dev, GPU_LOW_PARAM_VA_SIZE, &p_va);
    }
    int param_ok = param_rc == 0 && p_chip != 0 && p_gpu != 0 &&
                   p_gmem != 0 && p_va != 0;
    oa_snprintf(buf, sizeof(buf),
                "low param %s rc=%d chip=0x%llx gpu=%llu gmem=0x%llx va=0x%llx",
                ok_text(param_ok), param_rc, p_chip, p_gpu, p_gmem, p_va);
    log_line(buf);

    u64 bo_pa = 0;
    u32 *bo_mem = dma_alloc_page(LOW_TEST_SIZE, &bo_pa);
    if (!bo_mem) {
        log_line("low dma alloc failed");
        return -1;
    }
    static const u32 magic[4] = {
        0x13579bdfu, 0x2468ace0u, 0x0badc0deu, 0xfeedfaceu,
    };
    u64 dst_pa = bo_pa + 256u;
    u32 *cmd = bo_mem;
    u32 n = 0;
    cmd[n++] = pm4_pkt7(LOW_CP_MEM_WRITE, 6);
    cmd[n++] = (u32)dst_pa;
    cmd[n++] = (u32)(dst_pa >> 32);
    for (u32 i = 0; i < 4u; i++) {
        cmd[n++] = magic[i];
    }
    (void)mk_cache_flush((unsigned long)(uintptr_t)bo_mem, LOW_TEST_SIZE);

    gpu_bo_desc_t desc;
    desc.phys = bo_pa;
    desc.size = LOW_TEST_SIZE;
    desc.flags = GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE;
    gpu_bo_handle_t bo = GPU_BO_INVALID;
    rc = gpu_low_bo_import(dev, &desc, &bo);
    u64 gpu_va = 0;
    if (rc == 0) {
        rc = gpu_low_bo_gpuva(dev, bo, &gpu_va);
    }
    int import_ok = rc == 0 && bo != GPU_BO_INVALID && gpu_va == bo_pa;
    oa_snprintf(buf, sizeof(buf),
                "low bo %s rc=%d handle=%d gpuva=0x%llx", ok_text(import_ok),
                rc, bo, gpu_va);
    log_line(buf);

    gpu_fence_t fence = GPU_FENCE_INVALID;
    if (import_ok) {
        rc = gpu_low_submit_one(dev, GPU_LOW_ENGINE_TRANSFER, bo, 0,
                                n * 4u, GPU_FENCE_INVALID, &fence);
    }
    int poll = -1;
    int wait = -1;
    if (rc == 0) {
        wait = gpu_low_fence_wait(dev, fence, 1000u);
        poll = gpu_low_fence_poll(dev, fence);
    }
    volatile u32 *mem = (volatile u32 *)((unsigned char *)bo_mem + 256u);
    int magic_ok = mem[0] == magic[0] && mem[1] == magic[1] &&
                   mem[2] == magic[2] && mem[3] == magic[3];
    int submit_ok = import_ok && rc == 0 && wait == 0 && poll == 1 && magic_ok;
    oa_snprintf(buf, sizeof(buf),
                "low submit %s rc=%d fence=%d poll=%d wait=%d",
                ok_text(submit_ok), rc, fence, poll, wait);
    log_line(buf);
    oa_snprintf(buf, sizeof(buf), "low magic 0x%08x/0x%08x/0x%08x/0x%08x",
                mem[0], mem[1], mem[2], mem[3]);
    log_line(buf);

    static const u32 magic2[4] = {
        0x11223344u, 0x55667788u, 0x99aabbccu, 0xddeeff00u,
    };
    static const u32 magic3[4] = {
        0xa5a5a5a5u, 0x5a5a5a5au, 0x0f0f0f0fu, 0xf0f0f0f0u,
    };
    u32 *cmd2 = bo_mem + 16u;
    u32 *cmd3 = bo_mem + 32u;
    u64 dst2_pa = bo_pa + 288u;
    u64 dst3_pa = bo_pa + 320u;
    u32 n2 = 0;
    cmd2[n2++] = pm4_pkt7(LOW_CP_MEM_WRITE, 6);
    cmd2[n2++] = (u32)dst2_pa;
    cmd2[n2++] = (u32)(dst2_pa >> 32);
    for (u32 i = 0; i < 4u; i++) {
        cmd2[n2++] = magic2[i];
    }
    u32 n3 = 0;
    cmd3[n3++] = pm4_pkt7(LOW_CP_MEM_WRITE, 6);
    cmd3[n3++] = (u32)dst3_pa;
    cmd3[n3++] = (u32)(dst3_pa >> 32);
    for (u32 i = 0; i < 4u; i++) {
        cmd3[n3++] = magic3[i];
    }
    (void)mk_cache_flush((unsigned long)(uintptr_t)bo_mem, LOW_TEST_SIZE);

    gpu_fence_t f1 = GPU_FENCE_INVALID;
    gpu_fence_t f2 = GPU_FENCE_INVALID;
    gpu_job_builder_t jb = GPU_JOB_INVALID;
    int multi_rc = gpu_low_job_begin(dev, GPU_LOW_ENGINE_TRANSFER, 0,
                                     GPU_FENCE_INVALID, &jb);
    if (multi_rc == 0) {
        multi_rc = gpu_low_job_add_cmd(dev, jb, bo, 0, n * 4u);
    }
    if (multi_rc == 0) {
        multi_rc = gpu_low_job_add_cmd(dev, jb, bo, 64u, n2 * 4u);
    }
    if (multi_rc == 0) {
        multi_rc = gpu_low_job_add_bo(dev, jb, bo,
                                      GPU_BO_FLAG_READ | GPU_BO_FLAG_WRITE);
    }
    if (multi_rc == 0) {
        multi_rc = gpu_low_job_commit(dev, jb, &f1);
    }
    int submit2_rc = -1;
    if (multi_rc == 0 && import_ok) {
        gpu_job_builder_t job2 = GPU_JOB_INVALID;
        submit2_rc = gpu_low_job_begin(dev, GPU_LOW_ENGINE_TRANSFER, 0,
                                       GPU_FENCE_INVALID, &job2);
        if (submit2_rc == 0) {
            submit2_rc = gpu_low_job_add_cmd(dev, job2, bo, 128u, n3 * 4u);
        }
        if (submit2_rc == 0) {
            submit2_rc = gpu_low_job_commit(dev, job2, &f2);
        }
    }
    int prep_rc = -1;
    int finish_rc = -1;
    int w1 = -1;
    int w2 = -1;
    if (multi_rc == 0 && submit2_rc == 0) {
        prep_rc = gpu_low_bo_cpu_prep(dev, bo,
                                      GPU_BO_PREP_READ | GPU_BO_PREP_WRITE,
                                      1000u);
        finish_rc = gpu_low_bo_cpu_finish(dev, bo, GPU_BO_PREP_READ);
        w1 = gpu_low_fence_wait(dev, f1, 1000u);
        w2 = gpu_low_fence_wait(dev, f2, 1000u);
    }
    volatile u32 *mem2 = (volatile u32 *)((unsigned char *)bo_mem + 288u);
    volatile u32 *mem3 = (volatile u32 *)((unsigned char *)bo_mem + 320u);
    int mem2_ok = mem2[0] == magic2[0] && mem2[1] == magic2[1] &&
                  mem2[2] == magic2[2] && mem2[3] == magic2[3];
    int mem3_ok = mem3[0] == magic3[0] && mem3[1] == magic3[1] &&
                  mem3[2] == magic3[2] && mem3[3] == magic3[3];
    int func_ok = import_ok && multi_rc == 0 && submit2_rc == 0 &&
                  prep_rc == 0 && finish_rc == 0 && w1 == 0 && w2 == 0 &&
                  mem2_ok && mem3_ok;
    oa_snprintf(buf, sizeof(buf),
                "low async-job %s multi=%d submit2=%d prep=%d finish=%d "
                "f1=%d f2=%d w1=%d w2=%d mem2=%d mem3=%d",
                ok_text(func_ok), multi_rc, submit2_rc, prep_rc, finish_rc,
                f1, f2, w1, w2, mem2_ok, mem3_ok);
    log_line(buf);

    gpu_job_builder_t ab = GPU_JOB_INVALID;
    int abort_rc = gpu_low_job_begin(dev, GPU_LOW_ENGINE_TRANSFER, 0,
                                     GPU_FENCE_INVALID, &ab);
    if (abort_rc == 0) {
        abort_rc = gpu_low_job_add_cmd(dev, ab, bo, 0, n * 4u);
    }
    if (abort_rc == 0) {
        abort_rc = gpu_low_job_abort(dev, ab);
    }
    gpu_fence_t bad_fence = GPU_FENCE_INVALID;
    int abort_commit = gpu_low_job_commit(dev, ab, &bad_fence);
    int abort_ok = abort_rc == 0 && abort_commit < 0;
    oa_snprintf(buf, sizeof(buf), "low abort %s abort=%d commit=%d",
                ok_text(abort_ok), abort_rc, abort_commit);
    log_line(buf);

    int many_ok = 0;
    int many_count = 0;
    u64 many_pa = 0;
    u32 *many_mem = dma_alloc_page(48u * 4096u, &many_pa);
    if (many_mem) {
        gpu_bo_handle_t many[48];
        for (u32 i = 0; i < 48u; i++) {
            gpu_bo_desc_t d;
            d.phys = many_pa + i * 4096ull;
            d.size = 4096u;
            d.flags = GPU_BO_FLAG_READ;
            int mrc = gpu_low_bo_import(dev, &d, &many[i]);
            if (mrc != 0) {
                break;
            }
            many_count++;
        }
        many_ok = many_count == 48;
        for (int i = 0; i < many_count; i++) {
            (void)gpu_low_bo_destroy(dev, many[i]);
        }
        (void)mk_unmap_phys((unsigned long)(uintptr_t)many_mem,
                            48u * 4096u);
    }
    oa_snprintf(buf, sizeof(buf), "low many-bo %s count=%d",
                ok_text(many_ok), many_count);
    log_line(buf);

    gpu_low_status_t st;
    memset(&st, 0, sizeof(st));
    rc = gpu_low_status(dev, &st);
    oa_snprintf(buf, sizeof(buf), "low status %s ready=%u err=%u faults=%u",
                ok_text(rc == 0), st.ready, st.last_error, st.fault_count);
    log_line(buf);

    if (f2 != GPU_FENCE_INVALID) {
        (void)gpu_low_fence_destroy(dev, f2);
    }
    if (f1 != GPU_FENCE_INVALID) {
        (void)gpu_low_fence_destroy(dev, f1);
    }
    if (fence != GPU_FENCE_INVALID) {
        (void)gpu_low_fence_destroy(dev, fence);
    }
    if (bo != GPU_BO_INVALID) {
        (void)gpu_low_bo_destroy(dev, bo);
    }
    (void)mk_unmap_phys((unsigned long)(uintptr_t)bo_mem, LOW_TEST_SIZE);
    return submit_ok && param_ok && func_ok && abort_ok && many_ok ? 0 : -1;
}

static int drm_test(void) {
    char buf[192];
    int init_rc = oa_drm_init();
    if (init_rc != 0) {
        oa_snprintf(buf, sizeof(buf), "drm init failed rc=%d", init_rc);
        log_line(buf);
        return -1;
    }
    int fd = open("/dev/dri/renderD128", O_RDONLY);
    if (fd < 0) {
        oa_snprintf(buf, sizeof(buf), "drm open failed rc=%d", fd);
        log_line(buf);
        return -1;
    }
    drmVersionPtr ver = drmGetVersion(fd);
    int ver_ok = ver && ver->name && strcmp(ver->name, "msm") == 0 &&
                 ver->version_major == 1 && ver->version_minor >= 4;
    if (ver) {
        drmFreeVersion(ver);
    }
    int dup_fd = fcntl(fd, F_DUPFD_CLOEXEC, 3);
    int dup_ok = dup_fd >= 0 &&
                 drmGetNodeTypeFromFd(dup_fd) == DRM_NODE_RENDER;
    if (dup_fd >= 0) {
        (void)close(dup_fd);
    }
    struct oa_drm_msm_param p;
    memset(&p, 0, sizeof(p));
    p.pipe = OA_DRM_MSM_PIPE_3D0;
    p.param = OA_DRM_MSM_PARAM_GPU_ID;
    int rc = drmCommandWriteRead(fd, OA_DRM_MSM_GET_PARAM, &p,
                                 sizeof(p));
    int param_ok = rc == 0 && p.value == 690ull;

    struct oa_drm_msm_gem_new gn = {
        .size = 4096u,
        .flags = OA_DRM_MSM_BO_WC,
    };
    rc = drmCommandWriteRead(fd, OA_DRM_MSM_GEM_NEW, &gn, sizeof(gn));
    uint32_t handle = gn.handle;
    struct oa_drm_msm_gem_info gi = {
        .handle = handle,
        .info = OA_DRM_MSM_INFO_GET_IOVA,
    };
    int info_rc = rc == 0
                      ? drmCommandWriteRead(fd, OA_DRM_MSM_GEM_INFO, &gi,
                                            sizeof(gi))
                      : rc;
    unsigned long long iova = gi.value;
    gi.info = OA_DRM_MSM_INFO_GET_OFFSET;
    if (info_rc == 0) {
        info_rc = drmCommandWriteRead(fd, OA_DRM_MSM_GEM_INFO, &gi,
                                      sizeof(gi));
    }
    unsigned long long offset = gi.value;
    void *va = MAP_FAILED;
    if (info_rc == 0) {
        va = mmap(0, 4096u, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
                  (off_t)offset);
        if (va == MAP_FAILED) {
            info_rc = -1;
        }
    }
    int submit_rc = -1;
    int wait_rc = -1;
    int magic_ok = 0;
    if (info_rc == 0 && va && va != MAP_FAILED) {
        memset(va, 0, 4096u);
        static const u32 magic[4] = {
            0x13579bdfu, 0x2468ace0u, 0x0badc0deu, 0xfeedfaceu,
        };
        u32 *cmd = (u32 *)va;
        u64 dst = iova + 256u;
        u32 n = 0;
        cmd[n++] = pm4_pkt7(LOW_CP_MEM_WRITE, 6);
        cmd[n++] = (u32)dst;
        cmd[n++] = (u32)(dst >> 32);
        for (u32 i = 0; i < 4u; i++) {
            cmd[n++] = magic[i];
        }
        (void)mk_cache_flush((unsigned long)(uintptr_t)va, 4096u);
        struct oa_drm_msm_gem_submit_bo sb = {
            .flags = OA_DRM_MSM_SUBMIT_BO_READ |
                     OA_DRM_MSM_SUBMIT_BO_WRITE,
            .handle = handle,
        };
        struct oa_drm_msm_gem_submit_cmd sc = {
            .type = OA_DRM_MSM_SUBMIT_CMD_BUF,
            .submit_idx = 0,
            .submit_offset = 0,
            .size = n * 4u,
            .nr_relocs = 0,
        };
        struct oa_drm_msm_gem_submit sub;
        memset(&sub, 0, sizeof(sub));
        sub.flags = OA_DRM_MSM_PIPE_3D0;
        sub.nr_bos = 1;
        sub.nr_cmds = 1;
        sub.bos = (uint64_t)(uintptr_t)&sb;
        sub.cmds = (uint64_t)(uintptr_t)&sc;
        submit_rc = drmCommandWriteRead(fd, OA_DRM_MSM_GEM_SUBMIT, &sub,
                                        sizeof(sub));
        if (submit_rc == 0) {
            struct oa_drm_msm_wait_fence wf;
            memset(&wf, 0, sizeof(wf));
            wf.fence = sub.fence;
            wf.timeout.tv_sec = 1000000;
            wait_rc = drmCommandWrite(fd, OA_DRM_MSM_WAIT_FENCE, &wf,
                                      sizeof(wf));
        }
        volatile u32 *mem =
            (volatile u32 *)((unsigned char *)va + 256u);
        magic_ok = mem[0] == magic[0] && mem[1] == magic[1] &&
                   mem[2] == magic[2] && mem[3] == magic[3];
        if (va != MAP_FAILED) {
            (void)munmap(va, 4096u);
        }
    }
    if (handle != 0) {
        struct oa_drm_gem_close gc = {.handle = handle};
        (void)drmIoctl(fd, OA_DRM_IOCTL_GEM_CLOSE, &gc);
    }
    (void)close(fd);
    int ok = ver_ok && dup_ok && param_ok && info_rc == 0 &&
             submit_rc == 0 && wait_rc == 0 && magic_ok;
    oa_snprintf(buf, sizeof(buf),
                "drm %s ver=%d dup=%d param=%d info=%d submit=%d wait=%d "
                "magic=%d",
                ok_text(ok), ver_ok, dup_ok, param_ok, info_rc, submit_rc,
                wait_rc, magic_ok);
    log_line(buf);
    return ok ? 0 : -1;
}

int main(void) {
    char buf[160];
    int dev = gpu_open("gpu0");
    if (dev < 0) {
        oa_snprintf(buf, sizeof(buf), "open failed rc=%d", dev);
        log_line(buf);
        flush_log();
        mk_exit(1);
        return 1;
    }
    gpu_info_t info;
    if (gpu_info(dev, &info) == 0) {
        oa_snprintf(buf, sizeof(buf), "open ok chip=0x%08x power=0x%x",
                    info.chip_id, info.power_state);
        log_line(buf);
    } else {
        log_line("info failed");
    }
    int high_ok = comp_test(dev) == 0 && large_test(dev) == 0;
    (void)bench_test(dev);
    int low_ok = low_test(dev) == 0;
    int drm_ok = drm_test() == 0;
    oa_snprintf(buf, sizeof(buf), "result high=%s low=%s drm=%s",
                ok_text(high_ok), ok_text(low_ok), ok_text(drm_ok));
    log_line(buf);
    flush_log();
    (void)gpu_close(dev);
    mk_exit(high_ok && low_ok && drm_ok ? 0 : 1);
    return high_ok && low_ok && drm_ok ? 0 : 1;
}
