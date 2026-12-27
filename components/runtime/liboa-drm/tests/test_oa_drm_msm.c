/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Host unit test for the liboa-drm msm adapter with mocked gpu-low/libuser.
 */

#include "oa_drm_msm.h"
#include "xf86drm.h"
#include "gpu.h"
#include "gpu_low.h"
#include "libuser.h"
#include "libuser_fd.h"

#include <stdio.h>
#include <string.h>

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "check failed at line %d: %s\n", __LINE__,       \
                    #cond);                                                  \
            return 1;                                                        \
        }                                                                    \
    } while (0)

static int g_gpu_opens;
static int g_gpu_closes;
static int g_bo_destroys;
static int g_unmaps;
static int g_job_commits;
static int g_job_aborts;
static int g_cmd_count;
static int g_bo_count;
static unsigned int g_cmd_size;
static unsigned int g_cpu_prep_op;
static unsigned int g_cpu_prep_timeout;
static int g_fence_wait_calls;
static int g_fence_destroy_calls;
static gpu_bo_handle_t g_next_bo = 10;
static gpu_fence_t g_next_fence = 20;
static gpu_bo_handle_t g_last_cmd_bo;
static unsigned long long g_bo_phys[64];
static int g_bo_used[64];

typedef struct {
    int used;
    void *va;
    unsigned long long pa;
    unsigned long size;
} mock_alloc_t;

static mock_alloc_t g_allocs[4];
static unsigned char g_alloc_mem[4][16384];
static unsigned long long g_next_phys = 0x80000000ull;

int gpu_open(const char *name) {
    if (!name || strcmp(name, "gpu0") != 0) {
        return -22;
    }
    g_gpu_opens++;
    return 0;
}

int gpu_close(int dev) {
    if (dev != 0) {
        return -22;
    }
    g_gpu_closes++;
    return 0;
}

int gpu_low_get_param(int dev, unsigned int param,
                      unsigned long long *value) {
    if (dev != 0 || !value) {
        return -22;
    }
    switch (param) {
    case GPU_LOW_PARAM_CHIP_ID:
        *value = 0x06090000ull;
        return 0;
    case GPU_LOW_PARAM_GPU_ID:
        *value = 690ull;
        return 0;
    case GPU_LOW_PARAM_GMEM_SIZE:
        *value = 0x100000ull;
        return 0;
    case GPU_LOW_PARAM_GMEM_BASE:
        *value = 0x100000ull;
        return 0;
    case GPU_LOW_PARAM_VA_SIZE:
        *value = 1ull << 36;
        return 0;
    case GPU_LOW_PARAM_NR_PRIORITIES:
        *value = 1;
        return 0;
    default:
        return -95;
    }
}

int gpu_low_bo_import(int dev, const gpu_bo_desc_t *desc,
                      gpu_bo_handle_t *out) {
    if (dev != 0 || !desc || !out) {
        return -22;
    }
    gpu_bo_handle_t bo = g_next_bo++;
    if (bo >= 64) {
        return -12;
    }
    g_bo_used[bo] = 1;
    g_bo_phys[bo] = desc->phys;
    *out = bo;
    return 0;
}

int gpu_low_bo_destroy(int dev, gpu_bo_handle_t bo) {
    if (dev != 0 || bo < 0 || bo >= 64 || !g_bo_used[bo]) {
        return -22;
    }
    g_bo_used[bo] = 0;
    g_bo_destroys++;
    return 0;
}

int gpu_low_bo_gpuva(int dev, gpu_bo_handle_t bo,
                     unsigned long long *gpu_va) {
    if (dev != 0 || bo < 0 || bo >= 64 || !g_bo_used[bo] || !gpu_va) {
        return -22;
    }
    *gpu_va = g_bo_phys[bo];
    return 0;
}

int gpu_low_bo_cpu_prep(int dev, gpu_bo_handle_t bo, unsigned int op,
                        unsigned int timeout_ms) {
    if (dev != 0 || bo < 0 || bo >= 64 || !g_bo_used[bo]) {
        return -22;
    }
    g_cpu_prep_op = op;
    g_cpu_prep_timeout = timeout_ms;
    return 0;
}

int gpu_low_bo_cpu_finish(int dev, gpu_bo_handle_t bo, unsigned int op) {
    (void)op;
    if (dev != 0 || bo < 0 || bo >= 64 || !g_bo_used[bo]) {
        return -22;
    }
    return 0;
}

int gpu_low_job_begin(int dev, unsigned int engine, unsigned int flags,
                      gpu_fence_t wait_fence, gpu_job_builder_t *out_job) {
    if (dev != 0 || engine == 0 || flags != 0 ||
        wait_fence != GPU_FENCE_INVALID || !out_job) {
        return -22;
    }
    *out_job = 0;
    return 0;
}

int gpu_low_job_add_cmd(int dev, gpu_job_builder_t job,
                        gpu_bo_handle_t cmd_bo, unsigned int cmd_offset,
                        unsigned int cmd_size) {
    if (dev != 0 || job != 0 || cmd_bo < 0 || cmd_bo >= 64 ||
        !g_bo_used[cmd_bo] || cmd_size == 0 || (cmd_size & 3u) != 0 ||
        (cmd_offset & 3u) != 0) {
        return -22;
    }
    g_last_cmd_bo = cmd_bo;
    g_cmd_size = cmd_size;
    g_cmd_count++;
    return 0;
}

int gpu_low_job_add_bo(int dev, gpu_job_builder_t job, gpu_bo_handle_t bo,
                       unsigned int flags) {
    (void)flags;
    if (dev != 0 || job != 0 || bo < 0 || bo >= 64 || !g_bo_used[bo]) {
        return -22;
    }
    g_bo_count++;
    return 0;
}

int gpu_low_job_commit(int dev, gpu_job_builder_t job,
                       gpu_fence_t *out_fence) {
    if (dev != 0 || job != 0 || !out_fence || g_cmd_count == 0) {
        return -22;
    }
    g_job_commits++;
    *out_fence = g_next_fence++;
    return 0;
}

int gpu_low_job_abort(int dev, gpu_job_builder_t job) {
    if (dev != 0 || job != 0) {
        return -22;
    }
    g_job_aborts++;
    return 0;
}

int gpu_low_fence_wait(int dev, gpu_fence_t fence,
                       unsigned int timeout_ms) {
    (void)timeout_ms;
    if (dev != 0 || fence == GPU_FENCE_INVALID) {
        return -22;
    }
    g_fence_wait_calls++;
    return 0;
}

int gpu_low_fence_destroy(int dev, gpu_fence_t fence) {
    if (dev != 0 || fence == GPU_FENCE_INVALID) {
        return -22;
    }
    g_fence_destroy_calls++;
    return 0;
}

long mk_dma_alloc(unsigned long size, unsigned long align) {
    (void)align;
    if (size == 0 || size > 16384) {
        return -22;
    }
    for (int i = 0; i < 4; i++) {
        if (!g_allocs[i].used) {
            g_allocs[i].used = 1;
            g_allocs[i].va = g_alloc_mem[i];
            g_allocs[i].pa = g_next_phys;
            g_allocs[i].size = size;
            g_next_phys += 65536ull;
            memset(g_alloc_mem[i], 0, sizeof(g_alloc_mem[i]));
            return (long)(uintptr_t)g_alloc_mem[i];
        }
    }
    return -12;
}

long mk_phys(const void *va) {
    for (int i = 0; i < 4; i++) {
        if (g_allocs[i].used && g_allocs[i].va == va) {
            return (long)g_allocs[i].pa;
        }
    }
    return -22;
}

long mk_unmap_phys(unsigned long va, unsigned long size) {
    for (int i = 0; i < 4; i++) {
        if (g_allocs[i].used && g_allocs[i].va == (void *)(uintptr_t)va &&
            g_allocs[i].size == size) {
            g_allocs[i].used = 0;
            g_unmaps++;
            return 0;
        }
    }
    return -22;
}

long mk_monotonic_ms(void) {
    return 100000;
}

static int test_params_and_bo(void) {
    struct oa_drm_msm_param p;
    memset(&p, 0, sizeof(p));
    p.pipe = OA_DRM_MSM_PIPE_3D0;
    p.param = OA_DRM_MSM_PARAM_GPU_ID;
    CHECK(oa_drm_file_ioctl(0, OA_DRM_IOCTL_MSM_GET_PARAM, &p) == -22);

    CHECK(oa_drm_file_open(1) == 0);
    oa_drm_file_t *file = oa_drm_file_open(0);
    CHECK(file != 0);
    CHECK(g_gpu_opens == 1);
    CHECK(oa_drm_file_open_path("/dev/other") == 0);
    CHECK(g_gpu_opens == 1);

    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GET_PARAM, &p) == 0);
    CHECK(p.value == 690ull);
    p.param = OA_DRM_MSM_PARAM_CHIP_ID;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GET_PARAM, &p) == 0);
    CHECK(p.value == 0x06090000ull);
    p.param = OA_DRM_MSM_PARAM_UBWC_SWIZZLE;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GET_PARAM, &p) == 0);
    CHECK(p.value == 7);
    p.param = 0xff;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GET_PARAM, &p) == -95);

    struct oa_drm_msm_submitqueue sq = {0};
    sq.prio = 0;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_SUBMITQUEUE_NEW, &sq) ==
          0);
    CHECK(sq.id == 0);

    struct oa_drm_msm_gem_new gn = {
        .size = 4096,
        .flags = OA_DRM_MSM_BO_WC | OA_DRM_MSM_BO_SCANOUT,
    };
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_NEW, &gn) == 0);
    uint32_t handle = gn.handle;
    CHECK(handle != 0);

    struct oa_drm_msm_gem_info gi = {
        .handle = handle,
        .info = OA_DRM_MSM_INFO_GET_IOVA,
    };
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_INFO, &gi) == 0);
    CHECK(gi.value != 0);
    unsigned long long iova = gi.value;
    gi.info = OA_DRM_MSM_INFO_GET_OFFSET;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_INFO, &gi) == 0);
    CHECK(gi.value != 0);
    uint32_t mmap_handle = 0;
    CHECK(oa_drm_mmap_offset_lookup(file, gi.value, &mmap_handle) == 0);
    CHECK(mmap_handle == handle);
    void *mapped = 0;
    uint64_t mapped_size = 0;
    CHECK(oa_drm_file_map(file, gi.value, &mapped, &mapped_size) == 0);
    CHECK(mapped != 0 && mapped_size == 4096);
    gi.info = OA_DRM_MSM_INFO_GET_FLAGS;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_INFO, &gi) == 0);
    CHECK(gi.value == (OA_DRM_MSM_BO_WC | OA_DRM_MSM_BO_SCANOUT));

    unsigned int meta[2] = {0x12345678u, 0x9abcdef0u};
    struct oa_drm_msm_gem_info setm = {
        .handle = handle,
        .info = OA_DRM_MSM_INFO_SET_METADATA,
        .value = (uint64_t)(uintptr_t)meta,
        .len = sizeof(meta),
    };
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_INFO, &setm) == 0);
    unsigned int got[2] = {0};
    struct oa_drm_msm_gem_info getm = {
        .handle = handle,
        .info = OA_DRM_MSM_INFO_GET_METADATA,
        .value = (uint64_t)(uintptr_t)got,
        .len = sizeof(got),
    };
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_INFO, &getm) == 0);
    CHECK(got[0] == meta[0] && got[1] == meta[1]);

    struct oa_drm_msm_gem_cpu_prep prep = {
        .handle = handle,
        .op = OA_DRM_MSM_PREP_READ | OA_DRM_MSM_PREP_WRITE |
              OA_DRM_MSM_PREP_BOOST,
        .timeout = {.tv_sec = 100, .tv_nsec = 500000000ll},
    };
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_CPU_PREP, &prep) ==
          0);
    CHECK(g_cpu_prep_op == (GPU_BO_PREP_READ | GPU_BO_PREP_WRITE));
    CHECK(g_cpu_prep_timeout == 500);
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_CPU_FINI,
                            &(struct oa_drm_msm_gem_cpu_fini){.handle =
                                                                   handle}) ==
          0);

    struct oa_drm_msm_gem_submit_bo sb = {
        .flags = OA_DRM_MSM_SUBMIT_BO_READ | OA_DRM_MSM_SUBMIT_BO_WRITE,
        .handle = handle,
    };
    struct oa_drm_msm_gem_submit_cmd sc = {
        .type = OA_DRM_MSM_SUBMIT_CMD_BUF,
        .submit_idx = 0,
        .submit_offset = 0,
        .size = 16,
        .nr_relocs = 0,
    };
    struct oa_drm_msm_gem_submit submit;
    memset(&submit, 0, sizeof(submit));
    submit.flags = OA_DRM_MSM_PIPE_3D0 | OA_DRM_MSM_SUBMIT_NO_IMPLICIT;
    submit.nr_bos = 1;
    submit.nr_cmds = 1;
    submit.bos = (uint64_t)(uintptr_t)&sb;
    submit.cmds = (uint64_t)(uintptr_t)&sc;
    g_cmd_count = 0;
    g_bo_count = 0;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_SUBMIT, &submit) == 0);
    CHECK(submit.fence != 0);
    CHECK(submit.fence_fd == -1);
    CHECK(sb.presumed == iova);
    CHECK(g_cmd_count == 1 && g_bo_count == 1 && g_cmd_size == 16);
    CHECK(g_last_cmd_bo != GPU_BO_INVALID);
    CHECK(g_job_commits == 1);

    struct oa_drm_msm_wait_fence wf;
    memset(&wf, 0, sizeof(wf));
    wf.fence = submit.fence;
    wf.timeout.tv_sec = 200;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_WAIT_FENCE, &wf) == 0);
    CHECK(g_fence_wait_calls == 1);
    CHECK(g_fence_destroy_calls == 1);
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_WAIT_FENCE, &wf) == 0);
    CHECK(g_fence_wait_calls == 1);

    sc.nr_relocs = 1;
    submit.flags = OA_DRM_MSM_PIPE_3D0;
    unsigned long long old_fence = submit.fence;
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_SUBMIT, &submit) == -95);
    CHECK(g_job_aborts >= 1);
    sc.nr_relocs = 0;
    submit.fence = (uint32_t)old_fence;

    struct oa_drm_msm_gem_madvise madv = {
        .handle = handle,
        .madv = OA_DRM_MSM_MADV_WILLNEED,
    };
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_MSM_GEM_MADVISE, &madv) == 0);
    CHECK(madv.retained == 1);

    struct oa_drm_gem_close gc = {.handle = handle};
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_GEM_CLOSE, &gc) == 0);
    CHECK(g_bo_destroys == 1);
    CHECK(g_unmaps == 1);
    CHECK(oa_drm_file_ioctl(file, OA_DRM_IOCTL_GEM_CLOSE, &gc) == -22);

    oa_drm_file_close(file);
    CHECK(g_gpu_closes == 1);
    return 0;
}

/* Minimal libuser host stubs so the test exercises the real virtual-fd
 * table/device-dispatch path in libuser/src/fd.c. */
static long backend_open(const char *path, int flags, int mode) {
    (void)path;
    (void)flags;
    (void)mode;
    return -19;
}

const oa_fd_ops_t oa_backend_fd_ops = {
    .open = backend_open,
    .lseek = oa_fd_stub_lseek,
    .fstat = oa_fd_stub_fstat,
    .fsync = oa_fd_stub_fsync,
};

void oa_mmap_forget_fd(int fd) {
    (void)fd;
}

long oa_getpid(void) {
    return 1;
}

long oa_kill(long pid, long sig) {
    (void)pid;
    (void)sig;
    return 0;
}

long oa_sleep_ms(unsigned long ms) {
    (void)ms;
    return 0;
}

long long oa_clock_ms_for(int clockid) {
    (void)clockid;
    return 0;
}

int oa_sig_pending_for(unsigned long mask) {
    (void)mask;
    return 0;
}

int oa_sig_accept(unsigned long mask, oa_siginfo_t *info) {
    (void)mask;
    (void)info;
    return 0;
}

static int test_libdrm_shim(void) {
    drmDevicePtr devices[2] = {0};
    int count = drmGetDevices2(0, devices, 2);
    CHECK(count == 1);
    CHECK(strcmp(devices[0]->nodes[DRM_NODE_RENDER],
                 "/dev/dri/renderD128") == 0);
    CHECK(drmGetNodeTypeFromFd(0) < 0);
    drmFreeDevices(devices, count);
    CHECK(devices[0] == 0);

    CHECK(drmOpenWithType("missing", 0, DRM_NODE_RENDER) < 0);
    int fd = drmOpenWithType("msm", 0, DRM_NODE_RENDER);
    CHECK(fd >= OA_FD_BACKEND_MAX && fd < OA_FD_MAX);
    CHECK(oa_ioctl(0, 0, 0) < 0);
    CHECK(drmGetNodeTypeFromFd(fd) == DRM_NODE_RENDER);
    long dupfd = oa_dup(fd);
    CHECK(dupfd >= OA_FD_BACKEND_MAX && dupfd < OA_FD_MAX);
    CHECK(drmGetNodeTypeFromFd((int)dupfd) == DRM_NODE_RENDER);
    CHECK(oa_close((int)dupfd) == 0);
    CHECK(drmGetNodeTypeFromFd(fd) == DRM_NODE_RENDER);
    drmVersionPtr version = drmGetVersion(fd);
    CHECK(version != 0);
    CHECK(strcmp(version->name, "msm") == 0);
    CHECK(version->version_major == 1);
    CHECK(version->version_minor >= 4);
    drmFreeVersion(version);

    struct oa_drm_msm_param p;
    memset(&p, 0, sizeof(p));
    p.pipe = OA_DRM_MSM_PIPE_3D0;
    p.param = OA_DRM_MSM_PARAM_GPU_ID;
    CHECK(drmCommandWriteRead(fd, OA_DRM_MSM_GET_PARAM, &p,
                              sizeof(p)) == 0);
    CHECK(p.value == 690ull);
    p.param = OA_DRM_MSM_PARAM_CHIP_ID;
    CHECK(drmCommandWriteRead(fd, OA_DRM_MSM_GET_PARAM, &p,
                              sizeof(p)) == 0);
    CHECK(p.value == 0x06090000ull);

    struct oa_drm_msm_gem_new gn = {.size = 4096, .flags = 0};
    CHECK(drmCommandWriteRead(fd, OA_DRM_MSM_GEM_NEW, &gn,
                              sizeof(gn)) == 0);
    CHECK(gn.handle != 0);
    struct oa_drm_gem_close gc = {.handle = gn.handle};
    CHECK(drmIoctl(fd, OA_DRM_IOCTL_GEM_CLOSE, &gc) == 0);

    CHECK(drmClose(fd) == 0);
    CHECK(drmGetDevice2(fd, 0, &devices[0]) == 0);
    drmFreeDevice(&devices[0]);
    return 0;
}

int main(void) {
    CHECK(oa_drm_device_register(0, &oa_drm_msm_adapter, 0) == 0);
    if (test_params_and_bo() != 0) {
        return 1;
    }
    CHECK(oa_drm_device_unregister(0) == 0);
    if (test_libdrm_shim() != 0) {
        return 1;
    }
    puts("liboa-drm msm adapter unit tests passed");
    return 0;
}
