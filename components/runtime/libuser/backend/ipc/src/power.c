/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * power.v1 user-space client.  The generated device table selects either a
 * direct oa_power_ops_t driver or the power service IPC endpoint; IPC uses
 * one 4 KiB SHM page for power_status_t snapshots.
 */

#include "power.h"
#include "power_ops.h"
#include "power_ipc.h"
#include "mk.h"
#include "oa_power_app.generated.h"

#define OA_POWER_WEAK __attribute__((weak))

static int g_power_call_ep;
static int g_power_remote_ready;
static long g_power_shm_id;
static unsigned int g_power_shm_token;
static unsigned char *g_power_shm;

static long power_call(mk_msg_t *msg) {
    if (!msg || g_power_call_ep <= 0) {
        return POWER_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_power_call_ep, msg);
}

#include "power_ipc_client.generated.h"

static const oa_power_device_t *power_device(void) {
    const oa_power_app_config_t *cfg = &g_oa_power_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    return &cfg->devices[0];
}

static int power_resolve_endpoint(const oa_power_device_t *device) {
    if (!device) {
        return POWER_IPC_NO_DEVICE;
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
    return POWER_IPC_NO_DEVICE;
}

static int power_remote_ensure(const oa_power_device_t *device) {
    if (g_power_remote_ready) {
        return 0;
    }
    int ep = power_resolve_endpoint(device);
    if (ep <= 0) {
        return POWER_IPC_NO_DEVICE;
    }
    g_power_call_ep = ep;
    if (g_power_shm_id <= 0) {
        g_power_shm_id =
            mk_shm_create(POWER_IPC_SHM_SIZE, MK_SHM_READ | MK_SHM_WRITE);
        if (g_power_shm_id <= 0) {
            return POWER_IPC_NO_MEMORY;
        }
        long mapped = mk_shm_map(g_power_shm_id, 0,
                                 MK_SHM_READ | MK_SHM_WRITE);
        if (mapped <= 0) {
            return POWER_IPC_NO_MEMORY;
        }
        g_power_shm = (unsigned char *)(unsigned long)mapped;
    }
    if (g_power_shm_token == 0) {
        long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)g_power_shm_id);
        if (token <= 0) {
            return POWER_IPC_NO_DEVICE;
        }
        g_power_shm_token = (unsigned int)token;
    }
    long rc = power_ipc_attach((unsigned long)POWER_IPC_MAGIC,
                               (unsigned long)POWER_IPC_VERSION,
                               g_power_shm_token);
    if (rc < 0) {
        return (int)rc;
    }
    g_power_remote_ready = 1;
    return 0;
}

OA_POWER_WEAK int power_init(void) {
    const oa_power_device_t *device = power_device();
    if (!device) {
        return POWER_IPC_NO_DEVICE;
    }
    if (device->binding == OA_POWER_BINDING_DIRECT) {
        return device->ops && device->ops->init ? device->ops->init() : -22;
    }
    int rc = power_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)power_ipc_init();
}

OA_POWER_WEAK int power_poll(void) {
    const oa_power_device_t *device = power_device();
    if (!device) {
        return POWER_IPC_NO_DEVICE;
    }
    if (device->binding == OA_POWER_BINDING_DIRECT) {
        return device->ops && device->ops->poll ? device->ops->poll() : -22;
    }
    int rc = power_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)power_ipc_poll();
}

OA_POWER_WEAK int power_get_status(power_status_t *out) {
    const oa_power_device_t *device = power_device();
    if (!device || !out) {
        return -22;
    }
    if (device->binding == OA_POWER_BINDING_DIRECT) {
        return device->ops && device->ops->get_status
                   ? device->ops->get_status(out)
                   : -22;
    }
    if (sizeof(power_status_t) > POWER_IPC_STATUS_MAX) {
        return -22;
    }
    int rc = power_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    rc = (int)power_ipc_get_status();
    if (rc < 0) {
        return rc;
    }
    memcpy(out, g_power_shm + POWER_IPC_STATUS_OFFSET, sizeof(*out));
    return 0;
}
