/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Minimal libdrm-compatible shim backed by liboa-drm + msm adapter.
 */

#include "xf86drm.h"

#include "oa_drm.h"
#include "oa_drm_msm.h"
#include "libuser.h"

#include <string.h>

extern void *calloc(unsigned long count, unsigned long size);
extern void free(void *ptr);

#define DRM_RENDER_NODE "/dev/dri/renderD128"
#define DRM_PRIMARY_NODE "/dev/dri/card0"

static const oa_fd_device_ops_t g_oa_drm_fd_ops;

static int oa_drm_dev_open(const char *path, int flags, void **handle) {
    (void)flags;
    if (!path || !handle) {
        return -22;
    }
    oa_drm_file_t *file = oa_drm_file_open_path(path);
    if (!file) {
        return -19;
    }
    *handle = file;
    return 0;
}

static void oa_drm_dev_close(void *handle) {
    oa_drm_file_close((oa_drm_file_t *)handle);
}

static long oa_drm_dev_ioctl(void *handle, unsigned long request, void *arg) {
    return oa_drm_file_ioctl((oa_drm_file_t *)handle, request, arg);
}

static long oa_drm_dev_mmap(void *handle, unsigned long len, int prot,
                            int flags, long long off) {
    (void)prot;
    (void)flags;
    if (!handle || len == 0 || off <= 0) {
        return -22;
    }
    void *addr = 0;
    uint64_t size = 0;
    int rc = oa_drm_file_map((oa_drm_file_t *)handle, (uint64_t)off, &addr,
                             &size);
    if (rc != 0) {
        return rc;
    }
    if ((uint64_t)len > size) {
        return -22;
    }
    return (long)(uintptr_t)addr;
}

static long oa_drm_dev_munmap(void *handle, void *addr, unsigned long len) {
    (void)handle;
    (void)addr;
    (void)len;
    /* BO memory is owned by the adapter and released on GEM_CLOSE. */
    return 0;
}

static const oa_fd_device_ops_t g_oa_drm_fd_ops = {
    .open = oa_drm_dev_open,
    .close = oa_drm_dev_close,
    .ioctl = oa_drm_dev_ioctl,
    .mmap = oa_drm_dev_mmap,
    .munmap = oa_drm_dev_munmap,
};

static int g_oa_drm_ready;

int oa_drm_init(void) {
    if (g_oa_drm_ready) {
        return 0;
    }
    if (oa_drm_device_count() == 0) {
        int rc = oa_drm_device_register(0, &oa_drm_msm_adapter, 0);
        if (rc != 0 && rc != -16) {
            return rc;
        }
    }
    int rc = oa_fd_device_register("/dev/dri/", &g_oa_drm_fd_ops);
    if (rc != 0) {
        return rc;
    }
    g_oa_drm_ready = 1;
    return 0;
}

static void oa_drm_libdrm_ensure_device(void) {
    (void)oa_drm_init();
}

static oa_drm_file_t *oa_drm_file_from_fd(int fd) {
    return (oa_drm_file_t *)oa_fd_device_handle(fd, &g_oa_drm_fd_ops);
}

static char *oa_drm_dup(const char *text) {
    if (!text) {
        return 0;
    }
    unsigned long len = strlen(text) + 1;
    char *copy = (char *)calloc(1, len);
    if (copy) {
        memcpy(copy, text, len);
    }
    return copy;
}

static drmDevicePtr oa_drm_make_device(int index) {
    (void)index;
    drmDevicePtr device = (drmDevicePtr)calloc(1, sizeof(*device));
    if (!device) {
        return 0;
    }
    device->nodes[DRM_NODE_RENDER] = oa_drm_dup(DRM_RENDER_NODE);
    device->available_nodes = 1 << DRM_NODE_RENDER;
    device->bustype = DRM_BUS_PLATFORM;
    device->businfo.platform =
        (drmPlatformBusInfoPtr)calloc(1, sizeof(drmPlatformBusInfo));
    if (device->businfo.platform) {
        strcpy(device->businfo.platform->fullname, "/soc/gpu");
    }
    if (!device->nodes[DRM_NODE_RENDER] || !device->businfo.platform) {
        for (int i = 0; i < DRM_NODE_MAX; i++) {
            free(device->nodes[i]);
        }
        free(device->businfo.platform);
        free(device);
        return 0;
    }
    return device;
}

static void oa_drm_destroy_device(drmDevicePtr device) {
    if (!device) {
        return;
    }
    for (int i = 0; i < DRM_NODE_MAX; i++) {
        free(device->nodes[i]);
    }
    if (device->bustype == DRM_BUS_PLATFORM) {
        free(device->businfo.platform);
        free(device->deviceinfo.platform);
    } else if (device->bustype == DRM_BUS_PCI) {
        free(device->businfo.pci);
        free(device->deviceinfo.pci);
    } else {
        free(device->businfo.host1x);
    }
    free(device);
}

int drmGetDevices2(unsigned int flags, drmDevicePtr devices[],
                   int max_devices) {
    (void)flags;
    oa_drm_libdrm_ensure_device();
    int count = oa_drm_device_count();
    if (count <= 0) {
        return 0;
    }
    if (!devices || max_devices <= 0) {
        return count;
    }
    int filled = 0;
    for (int i = 0; i < count && filled < max_devices; i++) {
        drmDevicePtr device = oa_drm_make_device(i);
        if (!device) {
            break;
        }
        devices[filled++] = device;
    }
    return filled;
}

void drmFreeDevices(drmDevicePtr devices[], int count) {
    if (!devices) {
        return;
    }
    for (int i = 0; i < count; i++) {
        oa_drm_destroy_device(devices[i]);
        devices[i] = 0;
    }
}

int drmGetDevice2(int fd, uint32_t flags, drmDevicePtr *device) {
    (void)fd;
    (void)flags;
    if (!device) {
        return -22;
    }
    oa_drm_libdrm_ensure_device();
    *device = oa_drm_make_device(0);
    return *device ? 0 : -12;
}

void drmFreeDevice(drmDevicePtr *device) {
    if (!device) {
        return;
    }
    oa_drm_destroy_device(*device);
    *device = 0;
}

int drmDevicesEqual(drmDevicePtr a, drmDevicePtr b) {
    if (!a || !b || !a->nodes[DRM_NODE_RENDER] ||
        !b->nodes[DRM_NODE_RENDER]) {
        return 0;
    }
    return strcmp(a->nodes[DRM_NODE_RENDER], b->nodes[DRM_NODE_RENDER]) == 0
               ? 1
               : 0;
}

int drmGetDeviceFromDevId(uint64_t dev_id, uint32_t flags,
                          drmDevicePtr *device) {
    (void)dev_id;
    return drmGetDevice2(-1, flags, device);
}

char *drmGetDeviceNameFromFd2(int fd) {
    (void)fd;
    return oa_drm_dup(DRM_RENDER_NODE);
}

char *drmGetPrimaryDeviceNameFromFd(int fd) {
    (void)fd;
    return oa_drm_dup(DRM_PRIMARY_NODE);
}

char *drmGetRenderDeviceNameFromFd(int fd) {
    (void)fd;
    return oa_drm_dup(DRM_RENDER_NODE);
}

int drmGetNodeTypeFromFd(int fd) {
    return oa_drm_file_from_fd(fd) ? DRM_NODE_RENDER : -1;
}

int drmGetMagic(int fd, uint32_t *magic) {
    (void)fd;
    if (!magic) {
        return -22;
    }
    *magic = 0;
    return 0;
}

int drmAuthMagic(int fd, uint32_t magic) {
    (void)fd;
    (void)magic;
    return 0;
}

int drmOpenWithType(const char *name, const char *busid, int type) {
    (void)busid;
    (void)type;
    if (oa_drm_init() != 0) {
        return -19;
    }
    if (name && name[0] && oa_drm_device_find(name) < 0) {
        return -2;
    }
    return (int)oa_open(DRM_RENDER_NODE, 0, 0);
}

int drmOpen(const char *name, const char *busid) {
    return drmOpenWithType(name, busid, DRM_NODE_RENDER);
}

int drmClose(int fd) {
    if (!oa_drm_file_from_fd(fd)) {
        return -22;
    }
    return (int)oa_close(fd);
}

drmVersionPtr drmGetVersion(int fd) {
    oa_drm_libdrm_ensure_device();
    drmVersionPtr version = (drmVersionPtr)calloc(1, sizeof(*version));
    if (!version) {
        return 0;
    }
    const char *name = "msm";
    oa_drm_file_t *file = oa_drm_file_from_fd(fd);
    if (file) {
        int index = oa_drm_file_device_index(file);
        if (index >= 0 && oa_drm_device_name(index)) {
            name = oa_drm_device_name(index);
        }
    }
    version->version_major = 1;
    version->version_minor = strcmp(name, "msm") == 0 ? 9 : 0;
    version->version_patchlevel = 0;
    version->name = oa_drm_dup(name);
    version->date = oa_drm_dup("20260101");
    version->desc = oa_drm_dup("OS-Anything liboa-drm");
    if (!version->name || !version->date || !version->desc) {
        drmFreeVersion(version);
        return 0;
    }
    version->name_len = (int)strlen(version->name) + 1;
    version->date_len = (int)strlen(version->date) + 1;
    version->desc_len = (int)strlen(version->desc) + 1;
    return version;
}

void drmFreeVersion(drmVersionPtr version) {
    if (!version) {
        return;
    }
    free(version->name);
    free(version->date);
    free(version->desc);
    free(version);
}

static unsigned long oa_drm_command_request(int write_only,
                                            unsigned long command,
                                            unsigned long size) {
    unsigned int dir = write_only
                           ? OA_DRM_IOC_WRITE
                           : (OA_DRM_IOC_WRITE | OA_DRM_IOC_READ);
    return (unsigned long)OA_DRM_IOC(dir, 'd',
                                     OA_DRM_COMMAND_BASE + command, size);
}

int drmCommandWriteRead(int fd, unsigned long drmCommandIndex, void *data,
                        unsigned long size) {
    if (!oa_drm_file_from_fd(fd)) {
        return -22;
    }
    unsigned long request =
        oa_drm_command_request(0, drmCommandIndex, size);
    return (int)oa_ioctl(fd, request, data);
}

int drmCommandWrite(int fd, unsigned long drmCommandIndex, void *data,
                    unsigned long size) {
    if (!oa_drm_file_from_fd(fd)) {
        return -22;
    }
    unsigned long request =
        oa_drm_command_request(1, drmCommandIndex, size);
    return (int)oa_ioctl(fd, request, data);
}

int drmIoctl(int fd, unsigned long request, void *arg) {
    if (!oa_drm_file_from_fd(fd)) {
        return -22;
    }
    return (int)oa_ioctl(fd, request, arg);
}

int drmGetCap(int fd, uint64_t capability, uint64_t *value) {
    if (!value) {
        return -22;
    }
    oa_drm_file_t *file = oa_drm_file_from_fd(fd);
    if (!file) {
        return -22;
    }
    return oa_drm_file_get_cap(file, capability, value);
}

int drmPrimeFDToHandle(int fd, int prime_fd, unsigned int *handle) {
    (void)fd;
    (void)prime_fd;
    if (handle) {
        *handle = 0;
    }
    return -95;
}

int drmPrimeHandleToFD(int fd, unsigned int handle, unsigned int flags,
                       int *prime_fd) {
    (void)fd;
    (void)handle;
    (void)flags;
    if (prime_fd) {
        *prime_fd = -1;
    }
    return -95;
}

static uint32_t g_oa_drm_syncobj_next = 1;

int drmSyncobjCreate(int fd, uint32_t flags, uint32_t *handle) {
    (void)fd;
    (void)flags;
    if (!handle) {
        return -22;
    }
    *handle = g_oa_drm_syncobj_next++;
    if (*handle == 0) {
        *handle = g_oa_drm_syncobj_next++;
    }
    return 0;
}

int drmSyncobjDestroy(int fd, uint32_t handle) {
    (void)fd;
    (void)handle;
    return 0;
}

int drmSyncobjHandleToFD(int fd, uint32_t handle, int *obj_fd) {
    (void)fd;
    (void)handle;
    if (obj_fd) {
        *obj_fd = -1;
    }
    return -95;
}

int drmSyncobjFDToHandle(int fd, int obj_fd, uint32_t *handle) {
    (void)fd;
    (void)obj_fd;
    if (handle) {
        *handle = 0;
    }
    return -95;
}

int drmSyncobjImportSyncFile(int fd, uint32_t handle, int sync_file_fd) {
    (void)fd;
    (void)handle;
    (void)sync_file_fd;
    return -95;
}

int drmSyncobjExportSyncFile(int fd, uint32_t handle, int *sync_file_fd) {
    (void)fd;
    (void)handle;
    if (sync_file_fd) {
        *sync_file_fd = -1;
    }
    return -95;
}

int drmSyncobjWait(int fd, const uint32_t *handles, unsigned num_handles,
                   int64_t timeout_nsec, unsigned flags,
                   uint32_t *first_signaled) {
    (void)fd;
    (void)timeout_nsec;
    (void)flags;
    if (!handles || num_handles == 0) {
        return -22;
    }
    if (first_signaled) {
        *first_signaled = handles[0];
    }
    return 0;
}

int drmSyncobjReset(int fd, const uint32_t *handles, uint32_t handle_count) {
    (void)fd;
    (void)handles;
    (void)handle_count;
    return 0;
}

int drmSyncobjSignal(int fd, const uint32_t *handles, uint32_t handle_count) {
    (void)fd;
    (void)handles;
    (void)handle_count;
    return 0;
}

int drmSyncobjTimelineSignal(int fd, const uint32_t *handles, uint64_t *points,
                             uint32_t handle_count) {
    (void)fd;
    (void)handles;
    (void)points;
    (void)handle_count;
    return 0;
}

int drmSyncobjTimelineWait(int fd, const uint32_t *handles, uint64_t *points,
                           unsigned num_handles, int64_t timeout_nsec,
                           unsigned flags, uint32_t *first_signaled) {
    (void)fd;
    (void)points;
    (void)timeout_nsec;
    (void)flags;
    if (!handles || num_handles == 0) {
        return -22;
    }
    if (first_signaled) {
        *first_signaled = handles[0];
    }
    return 0;
}

int drmSyncobjQuery2(int fd, const uint32_t *handles, uint64_t *points,
                     uint32_t handle_count, uint32_t flags) {
    (void)fd;
    (void)flags;
    if (points) {
        for (uint32_t i = 0; i < handle_count; i++) {
            points[i] = 0;
        }
    }
    return 0;
}

int drmSyncobjTransfer(int fd, uint32_t dst_handle, uint64_t dst_point,
                       uint32_t src_handle, uint64_t src_point,
                       uint32_t flags) {
    (void)fd;
    (void)dst_handle;
    (void)dst_point;
    (void)src_handle;
    (void)src_point;
    (void)flags;
    return 0;
}
