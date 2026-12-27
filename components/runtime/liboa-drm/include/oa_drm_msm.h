/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal MSM DRM UAPI subset used by the liboa-drm msm adapter.  Layouts
 * match the Linux msm_drm.h ABI so Mesa's freedreno/msm code can call
 * drmCommandWriteRead()/drmIoctl() without source changes.
 */

#ifndef OA_DRM_MSM_H
#define OA_DRM_MSM_H

#include <stdint.h>

#include "oa_drm.h"

/* Linux generic ioctl encoding (same value on arm64/x86_64). */
#ifndef OA_DRM_IOC
#define OA_DRM_IOC_NRSHIFT 0
#define OA_DRM_IOC_TYPESHIFT 8
#define OA_DRM_IOC_SIZESHIFT 16
#define OA_DRM_IOC_DIRSHIFT 30
#define OA_DRM_IOC_WRITE 1U
#define OA_DRM_IOC_READ 2U
#define OA_DRM_IOC(dir, type, nr, size)                                  \
    (((uint32_t)(dir) << OA_DRM_IOC_DIRSHIFT) |                          \
     ((uint32_t)(type) << OA_DRM_IOC_TYPESHIFT) |                        \
     ((uint32_t)(nr) << OA_DRM_IOC_NRSHIFT) |                            \
     ((uint32_t)(size) << OA_DRM_IOC_SIZESHIFT))
#define OA_DRM_IOW(nr, type)                                             \
    OA_DRM_IOC(OA_DRM_IOC_WRITE, 'd', (nr), sizeof(type))
#define OA_DRM_IOWR(nr, type)                                            \
    OA_DRM_IOC(OA_DRM_IOC_WRITE | OA_DRM_IOC_READ, 'd', (nr), sizeof(type))
#endif

#define OA_DRM_COMMAND_BASE 0x40

struct oa_drm_gem_close {
    uint32_t handle;
    uint32_t pad;
};

#define OA_DRM_IOCTL_GEM_CLOSE OA_DRM_IOW(0x09, struct oa_drm_gem_close)

struct oa_drm_msm_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

struct oa_drm_msm_param {
    uint32_t pipe;
    uint32_t param;
    uint64_t value;
    uint32_t len;
    uint32_t pad;
};

struct oa_drm_msm_gem_new {
    uint64_t size;
    uint32_t flags;
    uint32_t handle;
};

struct oa_drm_msm_gem_info {
    uint32_t handle;
    uint32_t info;
    uint64_t value;
    uint32_t len;
    uint32_t pad;
};

struct oa_drm_msm_gem_cpu_prep {
    uint32_t handle;
    uint32_t op;
    struct oa_drm_msm_timespec timeout;
};

struct oa_drm_msm_gem_cpu_fini {
    uint32_t handle;
};

struct oa_drm_msm_gem_submit_reloc {
    uint32_t submit_offset;
    uint32_t or;
    int32_t shift;
    uint32_t reloc_idx;
    uint64_t reloc_offset;
};

struct oa_drm_msm_gem_submit_cmd {
    uint32_t type;
    uint32_t submit_idx;
    uint32_t submit_offset;
    uint32_t size;
    uint32_t pad;
    uint32_t nr_relocs;
    union {
        uint64_t relocs;
        uint64_t iova;
    };
};

struct oa_drm_msm_gem_submit_bo {
    uint32_t flags;
    uint32_t handle;
    uint64_t presumed;
};

struct oa_drm_msm_gem_submit {
    uint32_t flags;
    uint32_t fence;
    uint32_t nr_bos;
    uint32_t nr_cmds;
    uint64_t bos;
    uint64_t cmds;
    int32_t fence_fd;
    uint32_t queueid;
    uint64_t in_syncobjs;
    uint64_t out_syncobjs;
    uint32_t nr_in_syncobjs;
    uint32_t nr_out_syncobjs;
    uint32_t syncobj_stride;
    uint32_t pad;
};

struct oa_drm_msm_wait_fence {
    uint32_t fence;
    uint32_t flags;
    struct oa_drm_msm_timespec timeout;
    uint32_t queueid;
};

struct oa_drm_msm_gem_madvise {
    uint32_t handle;
    uint32_t madv;
    uint32_t retained;
};

struct oa_drm_msm_submitqueue {
    uint32_t flags;
    uint32_t prio;
    uint32_t id;
};

struct oa_drm_msm_submitqueue_query {
    uint64_t data;
    uint32_t id;
    uint32_t param;
    uint32_t len;
    uint32_t pad;
};

/* MSM pipe ids. */
#define OA_DRM_MSM_PIPE_NONE 0x00
#define OA_DRM_MSM_PIPE_2D0 0x01
#define OA_DRM_MSM_PIPE_2D1 0x02
#define OA_DRM_MSM_PIPE_3D0 0x10
#define OA_DRM_MSM_PIPE_ID_MASK 0xffff

/* MSM parameters. */
#define OA_DRM_MSM_PARAM_GPU_ID 0x01
#define OA_DRM_MSM_PARAM_GMEM_SIZE 0x02
#define OA_DRM_MSM_PARAM_CHIP_ID 0x03
#define OA_DRM_MSM_PARAM_MAX_FREQ 0x04
#define OA_DRM_MSM_PARAM_TIMESTAMP 0x05
#define OA_DRM_MSM_PARAM_GMEM_BASE 0x06
#define OA_DRM_MSM_PARAM_PRIORITIES 0x07
#define OA_DRM_MSM_PARAM_PP_PGTABLE 0x08
#define OA_DRM_MSM_PARAM_FAULTS 0x09
#define OA_DRM_MSM_PARAM_SUSPENDS 0x0a
#define OA_DRM_MSM_PARAM_SYSPROF 0x0b
#define OA_DRM_MSM_PARAM_COMM 0x0c
#define OA_DRM_MSM_PARAM_CMDLINE 0x0d
#define OA_DRM_MSM_PARAM_VA_START 0x0e
#define OA_DRM_MSM_PARAM_VA_SIZE 0x0f
#define OA_DRM_MSM_PARAM_HIGHEST_BANK_BIT 0x10
#define OA_DRM_MSM_PARAM_RAYTRACING 0x11
#define OA_DRM_MSM_PARAM_UBWC_SWIZZLE 0x12
#define OA_DRM_MSM_PARAM_MACROTILE_MODE 0x13
#define OA_DRM_MSM_PARAM_UCHE_TRAP_BASE 0x14
#define OA_DRM_MSM_PARAM_HAS_PRR 0x15
#define OA_DRM_MSM_PARAM_EN_VM_BIND 0x16

/* MSM BO flags. */
#define OA_DRM_MSM_BO_SCANOUT 0x00000001u
#define OA_DRM_MSM_BO_GPU_READONLY 0x00000002u
#define OA_DRM_MSM_BO_NO_SHARE 0x00000004u
#define OA_DRM_MSM_BO_CACHED 0x00010000u
#define OA_DRM_MSM_BO_WC 0x00020000u
#define OA_DRM_MSM_BO_UNCACHED 0x00040000u
#define OA_DRM_MSM_BO_CACHED_COHERENT 0x00080000u

/* MSM GEM info requests. */
#define OA_DRM_MSM_INFO_GET_OFFSET 0x00
#define OA_DRM_MSM_INFO_GET_IOVA 0x01
#define OA_DRM_MSM_INFO_SET_NAME 0x02
#define OA_DRM_MSM_INFO_GET_NAME 0x03
#define OA_DRM_MSM_INFO_SET_IOVA 0x04
#define OA_DRM_MSM_INFO_GET_FLAGS 0x05
#define OA_DRM_MSM_INFO_SET_METADATA 0x06
#define OA_DRM_MSM_INFO_GET_METADATA 0x07

/* MSM CPU prep flags. */
#define OA_DRM_MSM_PREP_READ 0x01u
#define OA_DRM_MSM_PREP_WRITE 0x02u
#define OA_DRM_MSM_PREP_NOSYNC 0x04u
#define OA_DRM_MSM_PREP_BOOST 0x08u

/* MSM submit command / BO flags. */
#define OA_DRM_MSM_SUBMIT_CMD_BUF 0x0001u
#define OA_DRM_MSM_SUBMIT_CMD_IB_TARGET_BUF 0x0002u
#define OA_DRM_MSM_SUBMIT_CMD_CTX_RESTORE_BUF 0x0003u
#define OA_DRM_MSM_SUBMIT_BO_READ 0x0001u
#define OA_DRM_MSM_SUBMIT_BO_WRITE 0x0002u
#define OA_DRM_MSM_SUBMIT_BO_DUMP 0x0004u
#define OA_DRM_MSM_SUBMIT_BO_NO_IMPLICIT 0x0008u

#define OA_DRM_MSM_SUBMIT_NO_IMPLICIT 0x80000000u
#define OA_DRM_MSM_SUBMIT_FENCE_FD_IN 0x40000000u
#define OA_DRM_MSM_SUBMIT_FENCE_FD_OUT 0x20000000u
#define OA_DRM_MSM_SUBMIT_SUDO 0x10000000u
#define OA_DRM_MSM_SUBMIT_SYNCOBJ_IN 0x08000000u
#define OA_DRM_MSM_SUBMIT_SYNCOBJ_OUT 0x04000000u
#define OA_DRM_MSM_SUBMIT_FENCE_SN_IN 0x02000000u
#define OA_DRM_MSM_SUBMIT_FLAGS_MASK                                      \
    (OA_DRM_MSM_SUBMIT_NO_IMPLICIT | OA_DRM_MSM_SUBMIT_FENCE_FD_IN |      \
     OA_DRM_MSM_SUBMIT_FENCE_FD_OUT | OA_DRM_MSM_SUBMIT_SUDO |            \
     OA_DRM_MSM_SUBMIT_SYNCOBJ_IN | OA_DRM_MSM_SUBMIT_SYNCOBJ_OUT |       \
     OA_DRM_MSM_SUBMIT_FENCE_SN_IN)

#define OA_DRM_MSM_SUBMITQUEUE_ALLOW_PREEMPT 0x00000001u
#define OA_DRM_MSM_SUBMITQUEUE_VM_BIND 0x00000002u

#define OA_DRM_MSM_MADV_WILLNEED 0u
#define OA_DRM_MSM_MADV_DONTNEED 1u

#define OA_DRM_MSM_GET_PARAM 0x00
#define OA_DRM_MSM_SET_PARAM 0x01
#define OA_DRM_MSM_GEM_NEW 0x02
#define OA_DRM_MSM_GEM_INFO 0x03
#define OA_DRM_MSM_GEM_CPU_PREP 0x04
#define OA_DRM_MSM_GEM_CPU_FINI 0x05
#define OA_DRM_MSM_GEM_SUBMIT 0x06
#define OA_DRM_MSM_WAIT_FENCE 0x07
#define OA_DRM_MSM_GEM_MADVISE 0x08
#define OA_DRM_MSM_SUBMITQUEUE_NEW 0x0a
#define OA_DRM_MSM_SUBMITQUEUE_CLOSE 0x0b
#define OA_DRM_MSM_SUBMITQUEUE_QUERY 0x0c

#define OA_DRM_IOCTL_MSM_GET_PARAM                                       \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GET_PARAM,              \
                struct oa_drm_msm_param)
#define OA_DRM_IOCTL_MSM_SET_PARAM                                       \
    OA_DRM_IOW(OA_DRM_COMMAND_BASE + OA_DRM_MSM_SET_PARAM,               \
               struct oa_drm_msm_param)
#define OA_DRM_IOCTL_MSM_GEM_NEW                                         \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GEM_NEW,                \
                struct oa_drm_msm_gem_new)
#define OA_DRM_IOCTL_MSM_GEM_INFO                                        \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GEM_INFO,               \
                struct oa_drm_msm_gem_info)
#define OA_DRM_IOCTL_MSM_GEM_CPU_PREP                                    \
    OA_DRM_IOW(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GEM_CPU_PREP,            \
               struct oa_drm_msm_gem_cpu_prep)
#define OA_DRM_IOCTL_MSM_GEM_CPU_FINI                                    \
    OA_DRM_IOW(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GEM_CPU_FINI,            \
               struct oa_drm_msm_gem_cpu_fini)
#define OA_DRM_IOCTL_MSM_GEM_SUBMIT                                      \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GEM_SUBMIT,             \
                struct oa_drm_msm_gem_submit)
#define OA_DRM_IOCTL_MSM_WAIT_FENCE                                      \
    OA_DRM_IOW(OA_DRM_COMMAND_BASE + OA_DRM_MSM_WAIT_FENCE,              \
               struct oa_drm_msm_wait_fence)
#define OA_DRM_IOCTL_MSM_GEM_MADVISE                                     \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_GEM_MADVISE,            \
                struct oa_drm_msm_gem_madvise)
#define OA_DRM_IOCTL_MSM_SUBMITQUEUE_NEW                                 \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_SUBMITQUEUE_NEW,        \
                struct oa_drm_msm_submitqueue)
#define OA_DRM_IOCTL_MSM_SUBMITQUEUE_CLOSE                               \
    OA_DRM_IOW(OA_DRM_COMMAND_BASE + OA_DRM_MSM_SUBMITQUEUE_CLOSE,       \
               uint32_t)
#define OA_DRM_IOCTL_MSM_SUBMITQUEUE_QUERY                               \
    OA_DRM_IOWR(OA_DRM_COMMAND_BASE + OA_DRM_MSM_SUBMITQUEUE_QUERY,      \
                struct oa_drm_msm_submitqueue_query)

extern const oa_drm_adapter_t oa_drm_msm_adapter;

#endif /* OA_DRM_MSM_H */
