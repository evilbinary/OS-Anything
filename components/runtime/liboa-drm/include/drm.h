/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal Linux DRM core UAPI subset used by the user-space liboa-drm
 * compatibility layer.  Mesa's full drm-uapi headers take precedence when
 * building Mesa; this header keeps standalone OSA builds self-contained.
 */

#ifndef _DRM_H_
#define _DRM_H_

#include <stdint.h>
#include <stddef.h>

#ifndef DRM_RDWR
#define DRM_RDWR 2
#endif
#ifndef DRM_CLOEXEC
#define DRM_CLOEXEC 0x80000u
#endif

#ifndef DRM_IOC
#define DRM_IOC(dir, type, nr, size)                                      \
    (((uint32_t)(dir) << 30) | ((uint32_t)(size) << 16) |                 \
     ((uint32_t)(type) << 8) | (uint32_t)(nr))
#define DRM_IOW(nr, type) DRM_IOC(1U, 'd', (nr), sizeof(type))
#define DRM_IOWR(nr, type) DRM_IOC(3U, 'd', (nr), sizeof(type))
#endif

struct drm_gem_close {
    uint32_t handle;
    uint32_t pad;
};

struct drm_gem_flink {
    uint32_t handle;
    uint32_t name;
};

struct drm_gem_open {
    uint32_t name;
    uint32_t handle;
    uint64_t size;
};

#define DRM_IOCTL_GEM_CLOSE DRM_IOW(0x09, struct drm_gem_close)
#define DRM_IOCTL_GEM_FLINK DRM_IOWR(0x0a, struct drm_gem_flink)
#define DRM_IOCTL_GEM_OPEN DRM_IOWR(0x0b, struct drm_gem_open)

#ifndef DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE
#define DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE (1U << 2)
#endif

struct drm_syncobj_timeline_wait {
    uint64_t handles;
    uint64_t points;
    int64_t timeout_nsec;
    uint32_t count_handles;
    uint32_t flags;
    uint32_t first_signaled;
    uint32_t pad;
    uint64_t deadline_nsec;
};

#define DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT \
    DRM_IOWR(0xCA, struct drm_syncobj_timeline_wait)

#endif /* _DRM_H_ */
