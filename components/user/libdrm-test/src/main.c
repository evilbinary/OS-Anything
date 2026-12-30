/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 */

#include "libuser.h"

#include <stdlib.h>
#include <string.h>
#include <xf86drm.h>

/* Declared by libdrm/drm.c and libgpu/src/gpu_client.c but not exported by
 * their minimal headers. */
void drm_driver_select(const char *name);
void gpu_present_shutdown(void);

int main(void) {
    oa_puts("[libdrm-test] start\n");
    char line[128];

    drmDevicePtr devices[4] = {0};
    int count = drmGetDevices2(0, devices, 4);
    int devices_ok = count == 1 && devices[0] != NULL &&
                     devices[0]->available_nodes ==
                         (1u << DRM_NODE_RENDER) &&
                     devices[0]->nodes[DRM_NODE_RENDER] != NULL &&
                     strcmp(devices[0]->nodes[DRM_NODE_RENDER], "/dev/null") == 0 &&
                     drmDevicesEqual(devices[0], devices[0]) == 1;
    if (devices_ok) {
        drmDevicePtr other = NULL;
        char *name = drmGetDeviceNameFromFd2(-1);
        devices_ok = drmGetDeviceFromDevId(0, 0, &other) == 0 &&
                     other != NULL &&
                     drmDevicesEqual(devices[0], other) == 1 &&
                     name != NULL && strcmp(name, "/dev/null") == 0;
        if (other) {
            drmFreeDevice(&other);
        }
        free(name);
    }
    oa_snprintf(line, sizeof(line), "[libdrm-test] devices %d\n",
                devices_ok ? (count > 0 ? count : 1) : 0);
    oa_puts(line);

    drm_driver_select("v3d");
    drmVersionPtr version = drmGetVersion(-1);
    int version_ok = version != NULL && version->version_major == 1 &&
                     version->name != NULL &&
                     strcmp(version->name, "v3d") == 0;
    if (version_ok) {
        oa_snprintf(line, sizeof(line), "[libdrm-test] version %d.%d.%d %s\n",
                    version->version_major, version->version_minor,
                    version->version_patchlevel, version->name);
        oa_puts(line);
    } else {
        oa_puts("[libdrm-test] version failed\n");
    }
    drmFreeVersion(version);

    drm_driver_select("panfrost");
    drmVersionPtr mali = drmGetVersion(-1);
    int driver_ok = mali != NULL && mali->name != NULL &&
                    strcmp(mali->name, "panfrost") == 0;
    if (driver_ok) {
        oa_snprintf(line, sizeof(line), "[libdrm-test] driver %s\n",
                    mali->name);
        oa_puts(line);
    } else {
        oa_puts("[libdrm-test] driver failed\n");
    }
    drmFreeVersion(mali);
    drm_driver_select("v3d");

    uint64_t value = 0;
    int cap_ok = drmGetCap(-1, DRM_CAP_PRIME, &value) == 0 &&
                 value == (DRM_PRIME_CAP_IMPORT | DRM_PRIME_CAP_EXPORT);
    oa_snprintf(line, sizeof(line), "[libdrm-test] cap prime=%s\n",
                cap_ok ? "3" : "fail");
    oa_puts(line);

    gpu_present_shutdown();
    int all = devices_ok && version_ok && driver_ok && cap_ok;
    if (count > 0) {
        drmFreeDevices(devices, count);
    }
    oa_puts(all ? "[libdrm-test] ok\n" : "[libdrm-test] fail\n");
    return all ? 0 : 1;
}
