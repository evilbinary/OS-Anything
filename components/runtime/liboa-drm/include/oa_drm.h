/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Generic user-space DRM compatibility core.  Vendor adapters plug their
 * ioctl translation into this table of per-open contexts, handle objects,
 * mmap offsets and adapter dispatch.
 */

#ifndef OA_DRM_H
#define OA_DRM_H

#include <stdint.h>

#define OA_DRM_MAX_DEVICES 4
#define OA_DRM_MAX_FILES 8
#define OA_DRM_MAX_HANDLES 512u
#define OA_DRM_MMAP_OFFSET_BASE 0x100000000ull

typedef struct oa_drm_file oa_drm_file_t;
typedef void (*oa_drm_release_fn)(void *owner, void *object);

typedef struct oa_drm_adapter {
    const char *name;
    int (*open)(oa_drm_file_t *file);
    void (*close)(oa_drm_file_t *file);
    int (*ioctl)(oa_drm_file_t *file, unsigned long request, void *arg);
    /* Optional CPU mapping lookup for mmap offset -> handle. */
    int (*map)(oa_drm_file_t *file, uint32_t handle, void **addr,
               uint64_t *size);
    /* Optional generic DRM capability query (DRM_CAP_*). */
    int (*get_cap)(oa_drm_file_t *file, uint64_t capability, uint64_t *value);
} oa_drm_adapter_t;

/* Device registry (one adapter per logical GPU device). */
int oa_drm_device_register(int index, const oa_drm_adapter_t *adapter,
                           void *backend);
int oa_drm_device_unregister(int index);
int oa_drm_device_count(void);
const char *oa_drm_device_name(int index);
int oa_drm_device_find(const char *name);

/* Register the default liboa-drm device + libuser /dev/dri/ handler. */
int oa_drm_init(void);

/* Per-open contexts (DRM fd equivalents). */
oa_drm_file_t *oa_drm_file_open(int index);
oa_drm_file_t *oa_drm_file_open_path(const char *path);
void oa_drm_file_close(oa_drm_file_t *file);
void *oa_drm_file_private(const oa_drm_file_t *file);
void oa_drm_file_set_private(oa_drm_file_t *file, void *priv);
void *oa_drm_file_device_data(const oa_drm_file_t *file);
int oa_drm_file_ioctl(oa_drm_file_t *file, unsigned long request, void *arg);
int oa_drm_file_get_cap(oa_drm_file_t *file, uint64_t capability,
                        uint64_t *value);

/* Per-context GEM-style handle table.  Handle 0 is invalid. */
uint32_t oa_drm_handle_add(oa_drm_file_t *file, void *object,
                           oa_drm_release_fn release, void *owner);
void *oa_drm_handle_get(const oa_drm_file_t *file, uint32_t handle);
int oa_drm_handle_remove(oa_drm_file_t *file, uint32_t handle);
int oa_drm_handle_count(const oa_drm_file_t *file);

/* Simulated mmap offsets (lookup token only; mapping is done by libuser). */
uint64_t oa_drm_mmap_offset_create(oa_drm_file_t *file, uint32_t handle);
int oa_drm_mmap_offset_lookup(const oa_drm_file_t *file, uint64_t offset,
                              uint32_t *handle);

/* Resolve a per-open context mmap offset through the adapter. */
int oa_drm_file_map(oa_drm_file_t *file, uint64_t offset, void **addr,
                    uint64_t *size);
int oa_drm_file_device_index(const oa_drm_file_t *file);

#endif /* OA_DRM_H */
