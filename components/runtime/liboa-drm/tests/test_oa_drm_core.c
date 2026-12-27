/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Host unit test for the generic liboa-drm core with a mock adapter.
 */

#include "oa_drm.h"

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

static int g_open_count;
static int g_close_count;
static int g_ioctl_count;
static int g_release_count;
static void *g_last_object;
static void *g_last_owner;
static void *g_last_ioctl_arg;
static unsigned long g_last_ioctl_request;
static int g_mock_ctx;

static int mock_open(oa_drm_file_t *file) {
    if (!file || oa_drm_file_private(file) != 0 ||
        oa_drm_file_device_data(file) != &g_mock_ctx) {
        return -22;
    }
    oa_drm_file_set_private(file, &g_mock_ctx);
    g_open_count++;
    return 0;
}

static void mock_close(oa_drm_file_t *file) {
    if (file && oa_drm_file_private(file) == &g_mock_ctx) {
        g_close_count++;
    }
}

static int mock_ioctl(oa_drm_file_t *file, unsigned long request, void *arg) {
    (void)file;
    g_ioctl_count++;
    g_last_ioctl_request = request;
    g_last_ioctl_arg = arg;
    return request == 0x1234ul ? 0 : -95;
}

static void mock_release(void *owner, void *object) {
    g_release_count++;
    g_last_owner = owner;
    g_last_object = object;
}

static const oa_drm_adapter_t g_mock_adapter = {
    .name = "mock",
    .open = mock_open,
    .close = mock_close,
    .ioctl = mock_ioctl,
};

int main(void) {
    int rc;
    CHECK(oa_drm_device_register(0, 0, 0) == -22);
    CHECK(oa_drm_device_register(4, &g_mock_adapter, &g_mock_ctx) == -22);
    CHECK(oa_drm_device_register(0, &g_mock_adapter, &g_mock_ctx) == 0);
    CHECK(oa_drm_device_register(0, &g_mock_adapter, &g_mock_ctx) == -16);
    CHECK(oa_drm_device_count() == 1);
    CHECK(strcmp(oa_drm_device_name(0), "mock") == 0);
    CHECK(oa_drm_device_find("mock") == 0);
    CHECK(oa_drm_device_find("missing") < 0);

    CHECK(oa_drm_file_open(1) == 0);
    oa_drm_file_t *a = oa_drm_file_open(0);
    oa_drm_file_t *b = oa_drm_file_open(0);
    CHECK(a != 0 && b != 0 && g_open_count == 2);
    CHECK(oa_drm_file_private(a) == &g_mock_ctx);
    CHECK(oa_drm_file_device_data(a) == &g_mock_ctx);

    int obj_a1 = 1;
    int obj_a2 = 2;
    int obj_b1 = 3;
    int owner = 4;
    uint32_t ha = oa_drm_handle_add(a, &obj_a1, mock_release, &owner);
    uint32_t ha2 = oa_drm_handle_add(a, &obj_a2, mock_release, &owner);
    uint32_t hb = oa_drm_handle_add(b, &obj_b1, 0, 0);
    CHECK(ha == 1 && ha2 == 2 && hb == 1);
    CHECK(oa_drm_handle_add(a, 0, mock_release, &owner) == 0);
    CHECK(oa_drm_handle_get(a, ha) == &obj_a1);
    CHECK(oa_drm_handle_get(b, hb) == &obj_b1);
    CHECK(oa_drm_handle_get(a, 0) == 0);
    CHECK(oa_drm_handle_get(a, 99) == 0);
    CHECK(oa_drm_handle_count(a) == 2);
    CHECK(oa_drm_handle_count(b) == 1);

    uint64_t off = oa_drm_mmap_offset_create(a, ha);
    CHECK(off != 0);
    CHECK(oa_drm_mmap_offset_create(a, ha) == off);
    uint32_t found = 0;
    CHECK(oa_drm_mmap_offset_lookup(a, off, &found) == 0 && found == ha);
    CHECK(oa_drm_mmap_offset_lookup(b, off, &found) == -22);
    CHECK(oa_drm_mmap_offset_create(a, 99) == 0);

    CHECK(oa_drm_file_ioctl(a, 0x1234ul, &obj_a2) == 0);
    CHECK(g_ioctl_count == 1);
    CHECK(g_last_ioctl_request == 0x1234ul);
    CHECK(g_last_ioctl_arg == &obj_a2);
    CHECK(oa_drm_file_ioctl(a, 0x5678ul, 0) == -95);
    CHECK(oa_drm_file_ioctl(0, 0x1234ul, 0) == -22);

    rc = oa_drm_handle_remove(a, ha);
    CHECK(rc == 0 && g_release_count == 1);
    CHECK(g_last_object == &obj_a1 && g_last_owner == &owner);
    CHECK(oa_drm_handle_get(a, ha) == 0);
    CHECK(oa_drm_handle_remove(a, ha) == -22);
    CHECK(oa_drm_mmap_offset_lookup(a, off, &found) == -22);

    CHECK(oa_drm_device_unregister(0) == -16);
    oa_drm_file_close(a);
    CHECK(g_release_count == 2);
    CHECK(g_last_object == &obj_a2);
    CHECK(g_close_count == 1);
    CHECK(oa_drm_handle_count(a) == -22);
    CHECK(oa_drm_file_private(a) == 0);

    uint32_t hb2 = oa_drm_handle_add(b, &obj_b1, 0, 0);
    CHECK(hb2 == 2);
    CHECK(oa_drm_handle_count(b) == 2);
    oa_drm_file_close(b);
    CHECK(g_close_count == 2);

    CHECK(oa_drm_device_unregister(0) == 0);
    CHECK(oa_drm_device_unregister(0) == -22);
    CHECK(oa_drm_device_count() == 0);
    CHECK(oa_drm_file_open(0) == 0);

    /* Handle table exhaustion and cleanup. */
    CHECK(oa_drm_device_register(0, &g_mock_adapter, &g_mock_ctx) == 0);
    a = oa_drm_file_open(0);
    CHECK(a != 0);
    uint32_t handles[OA_DRM_MAX_HANDLES];
    int obj = 5;
    for (uint32_t i = 0; i < OA_DRM_MAX_HANDLES; i++) {
        handles[i] = oa_drm_handle_add(a, &obj, 0, 0);
        CHECK(handles[i] == i + 1u);
    }
    CHECK(oa_drm_handle_add(a, &obj, 0, 0) == 0);
    CHECK(oa_drm_handle_count(a) == (int)OA_DRM_MAX_HANDLES);
    oa_drm_file_close(a);
    CHECK(oa_drm_device_unregister(0) == 0);

    puts("liboa-drm core unit tests passed");
    return 0;
}
