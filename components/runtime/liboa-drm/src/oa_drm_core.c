/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Generic user-space DRM compatibility core: device registration, per-open
 * contexts, handle tables, simulated mmap offsets and adapter dispatch.
 * No Linux DRM ioctl semantics live here; vendor adapters translate their
 * own UAPI to the unified OSA GPU service.
 */

#include "oa_drm.h"

#include <stdbool.h>
#include <string.h>

typedef struct {
    bool used;
    void *object;
    oa_drm_release_fn release;
    void *owner;
    uint64_t mmap_offset;
} oa_drm_handle_entry_t;

struct oa_drm_file {
    bool used;
    int device_index;
    const oa_drm_adapter_t *adapter;
    void *private_data;
    oa_drm_handle_entry_t handles[OA_DRM_MAX_HANDLES];
};

typedef struct {
    bool used;
    const oa_drm_adapter_t *adapter;
    void *backend;
} oa_drm_device_entry_t;

static oa_drm_device_entry_t g_devices[OA_DRM_MAX_DEVICES];
static oa_drm_file_t g_files[OA_DRM_MAX_FILES];
static oa_drm_file_t *g_fds[OA_DRM_MAX_FDS];

static bool oa_drm_device_valid(int index) {
    return index >= 0 && index < OA_DRM_MAX_DEVICES &&
           g_devices[index].used && g_devices[index].adapter;
}

static oa_drm_handle_entry_t *oa_drm_handle_entry(oa_drm_file_t *file,
                                                  uint32_t handle) {
    if (!file || !file->used || handle == 0 ||
        handle > OA_DRM_MAX_HANDLES) {
        return 0;
    }
    oa_drm_handle_entry_t *entry = &file->handles[handle - 1u];
    return entry->used ? entry : 0;
}

static const oa_drm_handle_entry_t *oa_drm_handle_entry_const(
    const oa_drm_file_t *file, uint32_t handle) {
    if (!file || !file->used || handle == 0 ||
        handle > OA_DRM_MAX_HANDLES) {
        return 0;
    }
    const oa_drm_handle_entry_t *entry = &file->handles[handle - 1u];
    return entry->used ? entry : 0;
}

int oa_drm_device_register(int index, const oa_drm_adapter_t *adapter,
                           void *backend) {
    if (index < 0 || index >= OA_DRM_MAX_DEVICES || !adapter ||
        !adapter->name || !adapter->name[0]) {
        return -22;
    }
    if (g_devices[index].used) {
        return -16;
    }
    g_devices[index].used = true;
    g_devices[index].adapter = adapter;
    g_devices[index].backend = backend;
    return 0;
}

int oa_drm_device_unregister(int index) {
    if (!oa_drm_device_valid(index)) {
        return -22;
    }
    for (int i = 0; i < OA_DRM_MAX_FILES; i++) {
        if (g_files[i].used && g_files[i].device_index == index) {
            return -16;
        }
    }
    memset(&g_devices[index], 0, sizeof(g_devices[index]));
    return 0;
}

int oa_drm_device_count(void) {
    int count = 0;
    for (int i = 0; i < OA_DRM_MAX_DEVICES; i++) {
        if (g_devices[i].used) {
            count++;
        }
    }
    return count;
}

const char *oa_drm_device_name(int index) {
    return oa_drm_device_valid(index) ? g_devices[index].adapter->name : 0;
}

int oa_drm_device_find(const char *name) {
    if (!name || !name[0]) {
        return -22;
    }
    for (int i = 0; i < OA_DRM_MAX_DEVICES; i++) {
        if (oa_drm_device_valid(i) &&
            strcmp(g_devices[i].adapter->name, name) == 0) {
            return i;
        }
    }
    return -2;
}

oa_drm_file_t *oa_drm_file_open(int index) {
    if (!oa_drm_device_valid(index)) {
        return 0;
    }
    oa_drm_file_t *file = 0;
    for (int i = 0; i < OA_DRM_MAX_FILES; i++) {
        if (!g_files[i].used) {
            file = &g_files[i];
            break;
        }
    }
    if (!file) {
        return 0;
    }
    memset(file, 0, sizeof(*file));
    file->used = true;
    file->device_index = index;
    file->adapter = g_devices[index].adapter;
    if (file->adapter->open) {
        int rc = file->adapter->open(file);
        if (rc != 0) {
            memset(file, 0, sizeof(*file));
            return 0;
        }
    }
    return file;
}

void oa_drm_file_close(oa_drm_file_t *file) {
    if (!file || !file->used) {
        return;
    }
    const oa_drm_adapter_t *adapter = file->adapter;
    for (int i = (int)OA_DRM_MAX_HANDLES - 1; i >= 0; i--) {
        oa_drm_handle_entry_t *entry = &file->handles[i];
        if (!entry->used) {
            continue;
        }
        if (entry->release) {
            entry->release(entry->owner, entry->object);
        }
        memset(entry, 0, sizeof(*entry));
    }
    if (adapter && adapter->close) {
        adapter->close(file);
    }
    memset(file, 0, sizeof(*file));
}

void *oa_drm_file_private(const oa_drm_file_t *file) {
    return file && file->used ? file->private_data : 0;
}

void oa_drm_file_set_private(oa_drm_file_t *file, void *priv) {
    if (file && file->used) {
        file->private_data = priv;
    }
}

void *oa_drm_file_device_data(const oa_drm_file_t *file) {
    if (!file || !file->used || !oa_drm_device_valid(file->device_index)) {
        return 0;
    }
    return g_devices[file->device_index].backend;
}

int oa_drm_file_ioctl(oa_drm_file_t *file, unsigned long request, void *arg) {
    if (!file || !file->used || !file->adapter) {
        return -22;
    }
    if (!file->adapter->ioctl) {
        return -95;
    }
    return file->adapter->ioctl(file, request, arg);
}

uint32_t oa_drm_handle_add(oa_drm_file_t *file, void *object,
                           oa_drm_release_fn release, void *owner) {
    if (!file || !file->used || !object) {
        return 0;
    }
    for (uint32_t i = 0; i < OA_DRM_MAX_HANDLES; i++) {
        oa_drm_handle_entry_t *entry = &file->handles[i];
        if (entry->used) {
            continue;
        }
        memset(entry, 0, sizeof(*entry));
        entry->used = true;
        entry->object = object;
        entry->release = release;
        entry->owner = owner;
        return i + 1u;
    }
    return 0;
}

void *oa_drm_handle_get(const oa_drm_file_t *file, uint32_t handle) {
    const oa_drm_handle_entry_t *entry =
        oa_drm_handle_entry_const(file, handle);
    return entry ? entry->object : 0;
}

int oa_drm_handle_remove(oa_drm_file_t *file, uint32_t handle) {
    oa_drm_handle_entry_t *entry = oa_drm_handle_entry(file, handle);
    if (!entry) {
        return -22;
    }
    if (entry->release) {
        entry->release(entry->owner, entry->object);
    }
    memset(entry, 0, sizeof(*entry));
    return 0;
}

int oa_drm_handle_count(const oa_drm_file_t *file) {
    if (!file || !file->used) {
        return -22;
    }
    int count = 0;
    for (uint32_t i = 0; i < OA_DRM_MAX_HANDLES; i++) {
        if (file->handles[i].used) {
            count++;
        }
    }
    return count;
}

uint64_t oa_drm_mmap_offset_create(oa_drm_file_t *file, uint32_t handle) {
    oa_drm_handle_entry_t *entry = oa_drm_handle_entry(file, handle);
    if (!entry) {
        return 0;
    }
    if (entry->mmap_offset == 0) {
        entry->mmap_offset = OA_DRM_MMAP_OFFSET_BASE +
                             ((uint64_t)(handle - 1u) << 12);
    }
    return entry->mmap_offset;
}

int oa_drm_mmap_offset_lookup(const oa_drm_file_t *file, uint64_t offset,
                              uint32_t *handle) {
    if (!file || !file->used || !handle || offset == 0) {
        return -22;
    }
    for (uint32_t i = 0; i < OA_DRM_MAX_HANDLES; i++) {
        const oa_drm_handle_entry_t *entry = &file->handles[i];
        if (entry->used && entry->mmap_offset == offset) {
            *handle = i + 1u;
            return 0;
        }
    }
    return -22;
}

static int oa_drm_fd_slot(int fd) {
    if (fd < OA_DRM_FD_BASE || fd >= OA_DRM_FD_BASE + OA_DRM_MAX_FDS) {
        return -1;
    }
    int slot = fd - OA_DRM_FD_BASE;
    return g_fds[slot] ? slot : -1;
}

int oa_drm_fd_open(int device_index) {
    oa_drm_file_t *file = oa_drm_file_open(device_index);
    if (!file) {
        return -12;
    }
    for (int i = 0; i < OA_DRM_MAX_FDS; i++) {
        if (!g_fds[i]) {
            g_fds[i] = file;
            return OA_DRM_FD_BASE + i;
        }
    }
    oa_drm_file_close(file);
    return -12;
}

int oa_drm_fd_open_name(const char *adapter_name) {
    int index = oa_drm_device_find(adapter_name);
    if (index < 0) {
        return index;
    }
    return oa_drm_fd_open(index);
}

int oa_drm_fd_open_path(const char *path) {
    if (!path || strncmp(path, "/dev/dri/", 9) != 0) {
        return -22;
    }
    for (int i = 0; i < OA_DRM_MAX_DEVICES; i++) {
        if (oa_drm_device_valid(i)) {
            return oa_drm_fd_open(i);
        }
    }
    return -2;
}

int oa_drm_file_device_index(const oa_drm_file_t *file) {
    return file && file->used ? file->device_index : -1;
}

int oa_drm_fd_close(int fd) {
    int slot = oa_drm_fd_slot(fd);
    if (slot < 0) {
        return -22;
    }
    oa_drm_file_close(g_fds[slot]);
    g_fds[slot] = 0;
    return 0;
}

oa_drm_file_t *oa_drm_fd_file(int fd) {
    int slot = oa_drm_fd_slot(fd);
    return slot < 0 ? 0 : g_fds[slot];
}

int oa_drm_fd_ioctl(int fd, unsigned long request, void *arg) {
    oa_drm_file_t *file = oa_drm_fd_file(fd);
    return file ? oa_drm_file_ioctl(file, request, arg) : -22;
}

int oa_drm_fd_mmap_lookup(int fd, uint64_t offset, uint32_t *handle) {
    oa_drm_file_t *file = oa_drm_fd_file(fd);
    return file ? oa_drm_mmap_offset_lookup(file, offset, handle) : -22;
}

int oa_drm_fd_map(int fd, uint64_t offset, void **addr, uint64_t *size) {
    oa_drm_file_t *file = oa_drm_fd_file(fd);
    if (!file || !addr || !size || !file->adapter ||
        !file->adapter->map) {
        return -22;
    }
    uint32_t handle = 0;
    int rc = oa_drm_mmap_offset_lookup(file, offset, &handle);
    if (rc != 0) {
        return rc;
    }
    return file->adapter->map(file, handle, addr, size);
}
