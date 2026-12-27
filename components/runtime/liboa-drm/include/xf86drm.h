/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal libdrm-compatible API surface backed by liboa-drm.  Mesa's
 * freedreno/loader code includes <xf86drm.h>; these functions map DRM fds
 * and commands onto the user-space liboa-drm core and vendor adapters.
 */

#ifndef OA_XF86DRM_H
#define OA_XF86DRM_H

#include <stdint.h>

#ifndef DRM_RDWR
#ifdef O_RDWR
#define DRM_RDWR O_RDWR
#else
#define DRM_RDWR 2
#endif
#endif
#ifndef DRM_CLOEXEC
#ifdef O_CLOEXEC
#define DRM_CLOEXEC O_CLOEXEC
#else
#define DRM_CLOEXEC 0x80000u
#endif
#endif
#ifndef DRM_IOCTL_BASE
#define DRM_IOCTL_BASE 'd'
#endif
#ifndef DRM_IOWR
#define DRM_IOWR(nr, type)                                              \
    (((uint32_t)(1U | 2U) << 30) | ((uint32_t)sizeof(type) << 16) |    \
     ((uint32_t)(nr) << 8) | (uint32_t)DRM_IOCTL_BASE)
#endif
#ifndef DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE
#define DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE (1U << 2)
#endif
#ifndef DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT
#define DRM_IOCTL_SYNCOBJ_TIMELINE_WAIT                                 \
    DRM_IOWR(0xCA, struct drm_syncobj_timeline_wait)
#endif

#define DRM_NODE_PRIMARY 0
#define DRM_NODE_CONTROL 1
#define DRM_NODE_RENDER 2
#define DRM_NODE_MAX 3

#define DRM_BUS_PCI 0
#define DRM_BUS_USB 1
#define DRM_BUS_PLATFORM 2
#define DRM_BUS_HOST1X 3

#define DRM_DIR_NAME "/dev/dri"
#define DRM_DEV_NAME "%s/card%d"
#define DRM_CONTROL_NODE_NAME "%s/controlD%d"
#define DRM_RENDER_NODE_NAME "%s/renderD%d"
#define DRM_PRIMARY_MINOR_NAME "card"
#define DRM_CONTROL_MINOR_NAME "controlD"
#define DRM_RENDER_MINOR_NAME "renderD"

typedef struct _drmVersion {
    int version_major;
    int version_minor;
    int version_patchlevel;
    int name_len;
    char *name;
    int date_len;
    char *date;
    int desc_len;
    char *desc;
} drmVersion, *drmVersionPtr;

typedef struct _drmPciBusInfo {
    uint16_t domain;
    uint8_t bus;
    uint8_t dev;
    uint8_t func;
} drmPciBusInfo, *drmPciBusInfoPtr;

typedef struct _drmPlatformBusInfo {
    char fullname[512];
} drmPlatformBusInfo, *drmPlatformBusInfoPtr;

typedef struct _drmHost1xBusInfo {
    char fullname[512];
} drmHost1xBusInfo, *drmHost1xBusInfoPtr;

typedef struct _drmPciDeviceInfo {
    uint16_t vendor_id;
    uint16_t device_id;
    uint16_t subvendor_id;
    uint16_t subdevice_id;
    uint8_t revision_id;
} drmPciDeviceInfo, *drmPciDeviceInfoPtr;

typedef struct _drmPlatformDeviceInfo {
    char **compatible;
} drmPlatformDeviceInfo, *drmPlatformDeviceInfoPtr;

typedef struct _drmDevice {
    char *nodes[DRM_NODE_MAX];
    int available_nodes;
    int bustype;
    union {
        drmPciBusInfoPtr pci;
        drmPlatformBusInfoPtr platform;
        drmHost1xBusInfoPtr host1x;
    } businfo;
    union {
        drmPciDeviceInfoPtr pci;
        drmPlatformDeviceInfoPtr platform;
        void *host1x;
    } deviceinfo;
} drmDevice, *drmDevicePtr;

#define DRM_CAP_DUMB_BUFFER 0x1
#define DRM_CAP_PRIME 0x5
#define DRM_CAP_ADDFB2_MODIFIERS 0x10
#define DRM_CAP_SYNCOBJ 0x13
#define DRM_CAP_SYNCOBJ_TIMELINE 0x14

#define DRM_PRIME_CAP_IMPORT 0x1
#define DRM_PRIME_CAP_EXPORT 0x2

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

int drmGetDevices2(unsigned int flags, drmDevicePtr devices[],
                   int max_devices);
void drmFreeDevices(drmDevicePtr devices[], int count);
int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device);
void drmFreeDevice(drmDevicePtr *device);
int drmDevicesEqual(drmDevicePtr a, drmDevicePtr b);
int drmGetDeviceFromDevId(uint64_t dev_id, uint32_t flags,
                          drmDevicePtr *device);
char *drmGetDeviceNameFromFd2(int fd);
char *drmGetPrimaryDeviceNameFromFd(int fd);
char *drmGetRenderDeviceNameFromFd(int fd);
int drmGetNodeTypeFromFd(int fd);
int drmGetMagic(int fd, uint32_t *magic);
int drmAuthMagic(int fd, uint32_t magic);

int drmOpen(const char *name, const char *busid);
int drmOpenWithType(const char *name, const char *busid, int type);
int drmClose(int fd);

drmVersionPtr drmGetVersion(int fd);
void drmFreeVersion(drmVersionPtr version);

int drmCommandWriteRead(int fd, unsigned long drmCommandIndex, void *data,
                        unsigned long size);
int drmCommandWrite(int fd, unsigned long drmCommandIndex, void *data,
                    unsigned long size);
int drmIoctl(int fd, unsigned long request, void *arg);
int drmGetCap(int fd, uint64_t capability, uint64_t *value);

int drmPrimeFDToHandle(int fd, int prime_fd, unsigned int *handle);
int drmPrimeHandleToFD(int fd, unsigned int handle, unsigned int flags,
                       int *prime_fd);

int drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle);
int drmSyncobjDestroy(int fd, uint32_t handle);
int drmSyncobjHandleToFD(int fd, uint32_t handle, int *obj_fd);
int drmSyncobjFDToHandle(int fd, int obj_fd, uint32_t *handle);
int drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_file_fd);
int drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_file_fd);
int drmSyncobjWait(int fd, const uint32_t *handles, unsigned num_handles,
                   int64_t timeout_nsec, unsigned flags,
                   uint32_t *first_signaled);
int drmSyncobjReset(int fd, const uint32_t *handles, uint32_t handle_count);
int drmSyncobjSignal(int fd, const uint32_t *handles, uint32_t handle_count);
int drmSyncobjTimelineSignal(int fd, const uint32_t *handles, uint64_t *points,
                             uint32_t handle_count);
int drmSyncobjTimelineWait(int fd, const uint32_t *handles, uint64_t *points,
                           unsigned num_handles, int64_t timeout_nsec,
                           unsigned flags, uint32_t *first_signaled);
int drmSyncobjQuery2(int fd, const uint32_t *handles, uint64_t *points,
                     uint32_t handle_count, uint32_t flags);
int drmSyncobjTransfer(int fd, uint32_t dst_handle, uint64_t dst_point,
                       uint32_t src_handle, uint64_t src_point,
                       uint32_t flags);

#endif /* OA_XF86DRM_H */
