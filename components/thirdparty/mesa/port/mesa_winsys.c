/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Mesa freedreno/msm winsys probe compiled with Mesa's own build flags.
 */

#include "freedreno_drmif.h"
#include "oa_drm.h"
#include "oa_mesa.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

int oa_mesa_winsys_probe(oa_mesa_winsys_probe_t *out) {
    if (!out) {
        return -22;
    }
    memset(out, 0, sizeof(*out));
    out->open_fd = -1;

    out->init_rc = oa_drm_init();
    if (out->init_rc != 0) {
        return out->init_rc;
    }

    errno = 0;
    int fd = drmOpenWithType("msm", 0, DRM_NODE_RENDER);
    out->open_fd = fd;
    out->open_errno = errno;
    if (fd < 0) {
        return -19;
    }

    drmVersionPtr version = drmGetVersion(fd);
    if (version) {
        out->version_ok = 1;
        out->version_minor = version->version_minor;
        drmFreeVersion(version);
    }

    errno = 0;
    struct fd_device *dev = fd_device_new(fd);
    out->dev_errno = errno;
    if (!dev) {
        (void)close(fd);
        return -19;
    }
    out->dev_ok = 1;

    errno = 0;
    struct fd_pipe *pipe = fd_pipe_new(dev, FD_PIPE_3D);
    out->pipe_errno = errno;
    if (pipe) {
        out->pipe_ok = 1;
        out->param_ok =
            fd_pipe_get_param(pipe, FD_GPU_ID, &out->gpu_id) == 0 &&
            fd_pipe_get_param(pipe, FD_CHIP_ID, &out->chip_id) == 0 &&
            fd_pipe_get_param(pipe, FD_GMEM_SIZE, &out->gmem) == 0;
    }
    if (pipe) {
        errno = 0;
        struct fd_bo *bo =
            fd_bo_new(dev, 4096, FD_BO_CACHED_COHERENT, "mesa-test");
        out->bo_errno = errno;
        if (bo) {
            out->bo_ok = 1;
            errno = 0;
            void *map = fd_bo_map(bo);
            out->map_errno = errno;
            if (map) {
                memset(map, 0, 4096);
                ((volatile uint32_t *)map)[0] = 0x1234abcdU;
                out->magic = ((volatile uint32_t *)map)[0];
                out->map_ok = out->magic == 0x1234abcdU;
            }
            fd_bo_del(bo);
        }
        fd_pipe_del(pipe);
    }
    fd_device_del(dev);
    (void)close(fd);
    return out->pipe_ok && out->param_ok && out->bo_ok && out->map_ok ? 0
                                                                      : -1;
}
