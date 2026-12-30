/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * bluetooth.v1 user-space client.  The generated device table selects either
 * a direct oa_bluetooth_ops_t driver or the bt service IPC endpoint; IPC uses
 * one 4 KiB SHM page for status, HCI parameters and event bytes.
 */

#include "bluetooth.h"
#include "bluetooth_ops.h"
#include "bluetooth_ipc.h"
#include "mk.h"
#include "oa_bluetooth_app.generated.h"

#define OA_BLUETOOTH_WEAK __attribute__((weak))

static int g_bluetooth_call_ep;
static int g_bluetooth_remote_ready;
static long g_bluetooth_shm_id;
static unsigned int g_bluetooth_shm_token;
static unsigned char *g_bluetooth_shm;

static long bluetooth_call(mk_msg_t *msg) {
    if (!msg || g_bluetooth_call_ep <= 0) {
        return BLUETOOTH_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_bluetooth_call_ep, msg);
}

#include "bluetooth_ipc_client.generated.h"

static const oa_bluetooth_device_t *bluetooth_device(void) {
    const oa_bluetooth_app_config_t *cfg = &g_oa_bluetooth_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    return &cfg->devices[0];
}

static int bluetooth_resolve_endpoint(const oa_bluetooth_device_t *device) {
    if (!device) {
        return BLUETOOTH_IPC_NO_DEVICE;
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
    return BLUETOOTH_IPC_NO_DEVICE;
}

static int bluetooth_remote_ensure(const oa_bluetooth_device_t *device) {
    if (g_bluetooth_remote_ready) {
        return 0;
    }
    int ep = bluetooth_resolve_endpoint(device);
    if (ep <= 0) {
        return BLUETOOTH_IPC_NO_DEVICE;
    }
    g_bluetooth_call_ep = ep;
    if (g_bluetooth_shm_id <= 0) {
        g_bluetooth_shm_id =
            mk_shm_create(BT_IPC_SHM_SIZE, MK_SHM_READ | MK_SHM_WRITE);
        if (g_bluetooth_shm_id <= 0) {
            return BLUETOOTH_IPC_NO_MEMORY;
        }
        long mapped = mk_shm_map(g_bluetooth_shm_id, 0,
                                 MK_SHM_READ | MK_SHM_WRITE);
        if (mapped <= 0) {
            return BLUETOOTH_IPC_NO_MEMORY;
        }
        g_bluetooth_shm = (unsigned char *)(unsigned long)mapped;
    }
    if (g_bluetooth_shm_token == 0) {
        long token =
            mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)g_bluetooth_shm_id);
        if (token <= 0) {
            return BLUETOOTH_IPC_NO_DEVICE;
        }
        g_bluetooth_shm_token = (unsigned int)token;
    }
    long rc = bluetooth_ipc_attach((unsigned long)BT_IPC_MAGIC,
                                   (unsigned long)BT_IPC_VERSION,
                                   g_bluetooth_shm_token);
    if (rc < 0) {
        return (int)rc;
    }
    g_bluetooth_remote_ready = 1;
    return 0;
}

OA_BLUETOOTH_WEAK int bt_init(void) {
    const oa_bluetooth_device_t *device = bluetooth_device();
    if (!device) {
        return BLUETOOTH_IPC_NO_DEVICE;
    }
    if (device->binding == OA_BLUETOOTH_BINDING_DIRECT) {
        return device->ops && device->ops->init ? device->ops->init() : -22;
    }
    int rc = bluetooth_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)bluetooth_ipc_init();
}

OA_BLUETOOTH_WEAK int bt_get_status(bt_status_t *out) {
    const oa_bluetooth_device_t *device = bluetooth_device();
    if (!device || !out) {
        return -22;
    }
    if (device->binding == OA_BLUETOOTH_BINDING_DIRECT) {
        return device->ops && device->ops->get_status
                   ? device->ops->get_status(out)
                   : -22;
    }
    if (sizeof(bt_status_t) > BT_IPC_STATUS_MAX) {
        return -22;
    }
    int rc = bluetooth_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    rc = (int)bluetooth_ipc_get_status();
    if (rc < 0) {
        return rc;
    }
    memcpy(out, g_bluetooth_shm + BT_IPC_STATUS_OFFSET, sizeof(*out));
    return 0;
}

OA_BLUETOOTH_WEAK int bt_command(unsigned short opcode,
                                 const unsigned char *params,
                                 unsigned int length, unsigned char *event,
                                 unsigned int cap) {
    const oa_bluetooth_device_t *device = bluetooth_device();
    if (!device) {
        return BLUETOOTH_IPC_NO_DEVICE;
    }
    if (device->binding == OA_BLUETOOTH_BINDING_DIRECT) {
        return device->ops && device->ops->command
                   ? device->ops->command(opcode, params, length, event, cap)
                   : -22;
    }
    if (length > BT_IPC_PARAMS_MAX || cap > BT_IPC_EVENT_MAX ||
        (length > 0 && !params) || (cap > 0 && !event)) {
        return -22;
    }
    int rc = bluetooth_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    if (length > 0) {
        memcpy(g_bluetooth_shm + BT_IPC_PARAMS_OFFSET, params, length);
    }
    long n = bluetooth_ipc_command((unsigned int)opcode, length, cap);
    if (n < 0) {
        return (int)n;
    }
    if (n > 0 && n <= (long)cap && event) {
        memcpy(event, g_bluetooth_shm + BT_IPC_EVENT_OFFSET, (unsigned long)n);
    }
    return (int)n;
}

OA_BLUETOOTH_WEAK int bt_read_event(unsigned char *event, unsigned int cap) {
    const oa_bluetooth_device_t *device = bluetooth_device();
    if (!device || !event || cap == 0) {
        return -22;
    }
    if (device->binding == OA_BLUETOOTH_BINDING_DIRECT) {
        return device->ops && device->ops->read_event
                   ? device->ops->read_event(event, cap)
                   : -22;
    }
    if (cap > BT_IPC_EVENT_MAX) {
        return -22;
    }
    int rc = bluetooth_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    long n = bluetooth_ipc_read_event(cap);
    if (n < 0) {
        return (int)n;
    }
    if (n > 0 && n <= (long)cap) {
        memcpy(event, g_bluetooth_shm + BT_IPC_EVENT_OFFSET, (unsigned long)n);
    }
    return (int)n;
}

OA_BLUETOOTH_WEAK int bt_reset(unsigned int enable) {
    const oa_bluetooth_device_t *device = bluetooth_device();
    if (!device) {
        return BLUETOOTH_IPC_NO_DEVICE;
    }
    if (device->binding == OA_BLUETOOTH_BINDING_DIRECT) {
        return device->ops && device->ops->reset ? device->ops->reset(enable)
                                                 : -22;
    }
    int rc = bluetooth_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)bluetooth_ipc_reset(enable);
}
