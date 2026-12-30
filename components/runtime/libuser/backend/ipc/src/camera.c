/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * camera.v1 user-space client.  The generated device table selects either a
 * direct oa_camera_ops_t driver or the camera service IPC endpoint; IPC uses
 * one 2 MiB SHM page for status and the packed RAW10 frame.
 */

#include "camera.h"
#include "camera_ops.h"
#include "camera_ipc.h"
#include "mk.h"
#include "oa_camera_app.generated.h"

#define OA_CAMERA_WEAK __attribute__((weak))

static int g_camera_call_ep;
static int g_camera_remote_ready;
static long g_camera_shm_id;
static unsigned int g_camera_shm_token;
static unsigned char *g_camera_shm;

static long camera_call(mk_msg_t *msg) {
    if (!msg || g_camera_call_ep <= 0) {
        return CAMERA_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_camera_call_ep, msg);
}

#include "camera_ipc_client.generated.h"

static const oa_camera_device_t *camera_device(void) {
    const oa_camera_app_config_t *cfg = &g_oa_camera_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    return &cfg->devices[0];
}

static int camera_resolve_endpoint(const oa_camera_device_t *device) {
    if (!device) {
        return CAMERA_IPC_NO_DEVICE;
    }
    if (device->endpoint > 0 &&
        mk_cap_token(MK_CAP_OBJ_ENDPOINT, (unsigned int)device->endpoint) > 0) {
        return device->endpoint;
    }
    if (device->service) {
        service_cap_handle_t cap;
        int rc = oa_service_cap_request(device->service, 1, 0, &cap);
        if (rc == 0 && cap.binding == SERVICE_BINDING_IPC &&
            cap.endpoint > 0) {
            if (cap.cap != 0) {
                mk_ipc_bind_cap(cap.endpoint, cap.cap);
            }
            return cap.endpoint;
        }
    }
    return CAMERA_IPC_NO_DEVICE;
}

static int camera_remote_ensure(const oa_camera_device_t *device) {
    if (g_camera_remote_ready) {
        return 0;
    }
    int ep = camera_resolve_endpoint(device);
    if (ep <= 0) {
        return CAMERA_IPC_NO_DEVICE;
    }
    g_camera_call_ep = ep;
    if (g_camera_shm_id <= 0) {
        g_camera_shm_id =
            mk_shm_create(CAMERA_IPC_SHM_SIZE, MK_SHM_READ | MK_SHM_WRITE);
        if (g_camera_shm_id <= 0) {
            return CAMERA_IPC_NO_MEMORY;
        }
        long mapped = mk_shm_map(g_camera_shm_id, 0,
                                 MK_SHM_READ | MK_SHM_WRITE);
        if (mapped <= 0) {
            return CAMERA_IPC_NO_MEMORY;
        }
        g_camera_shm = (unsigned char *)(unsigned long)mapped;
    }
    if (g_camera_shm_token == 0) {
        long token =
            mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)g_camera_shm_id);
        if (token <= 0) {
            return CAMERA_IPC_NO_DEVICE;
        }
        g_camera_shm_token = (unsigned int)token;
    }
    long rc = camera_ipc_attach((unsigned long)CAMERA_IPC_MAGIC,
                                (unsigned long)CAMERA_IPC_VERSION,
                                g_camera_shm_token);
    if (rc < 0) {
        return (int)rc;
    }
    g_camera_remote_ready = 1;
    return 0;
}

OA_CAMERA_WEAK int camera_init(void) {
    const oa_camera_device_t *device = camera_device();
    if (!device) {
        return CAMERA_IPC_NO_DEVICE;
    }
    if (device->binding == OA_CAMERA_BINDING_DIRECT) {
        return device->ops && device->ops->init ? device->ops->init() : -22;
    }
    int rc = camera_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)camera_ipc_init();
}

OA_CAMERA_WEAK int camera_get_status(camera_status_t *out) {
    const oa_camera_device_t *device = camera_device();
    if (!device || !out) {
        return -22;
    }
    if (device->binding == OA_CAMERA_BINDING_DIRECT) {
        return device->ops && device->ops->get_status
                   ? device->ops->get_status(out)
                   : -22;
    }
    if (sizeof(camera_status_t) > CAMERA_IPC_STATUS_MAX) {
        return -22;
    }
    int rc = camera_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    rc = (int)camera_ipc_get_status();
    if (rc < 0) {
        return rc;
    }
    memcpy(out, g_camera_shm + CAMERA_IPC_STATUS_OFFSET, sizeof(*out));
    return 0;
}

OA_CAMERA_WEAK int camera_set_streaming(unsigned int enable) {
    const oa_camera_device_t *device = camera_device();
    if (!device) {
        return CAMERA_IPC_NO_DEVICE;
    }
    if (device->binding == OA_CAMERA_BINDING_DIRECT) {
        return device->ops && device->ops->set_streaming
                   ? device->ops->set_streaming(enable)
                   : -22;
    }
    int rc = camera_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)camera_ipc_set_streaming(enable);
}

OA_CAMERA_WEAK int camera_capture_raw10(unsigned char *dst, unsigned int cap) {
    const oa_camera_device_t *device = camera_device();
    if (!device || !dst) {
        return -22;
    }
    if (device->binding == OA_CAMERA_BINDING_DIRECT) {
        return device->ops && device->ops->capture_raw10
                   ? device->ops->capture_raw10(dst, cap)
                   : -22;
    }
    int rc = camera_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    long n = camera_ipc_capture_raw10(cap);
    if (n < 0) {
        return (int)n;
    }
    if (n > 0) {
        if ((unsigned long)n > (unsigned long)cap ||
            (unsigned long)n > (unsigned long)CAMERA_IPC_FRAME_CAP) {
            return -22;
        }
        memcpy(dst, g_camera_shm + CAMERA_IPC_FRAME_OFFSET, (unsigned long)n);
    }
    return (int)n;
}

OA_CAMERA_WEAK int camera_set_param(unsigned int param, unsigned int value) {
    const oa_camera_device_t *device = camera_device();
    if (!device) {
        return CAMERA_IPC_NO_DEVICE;
    }
    if (device->binding == OA_CAMERA_BINDING_DIRECT) {
        return device->ops && device->ops->set_param
                   ? device->ops->set_param(param, value)
                   : -22;
    }
    int rc = camera_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)camera_ipc_set_param(param, value);
}
