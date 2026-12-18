/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * fan.v1 user-space client.  The per-process generated device table
 * (oa_fan_app.generated.h) selects either a direct oa_fan_ops_t
 * implementation or the fan service IPC endpoint.  The public fan_* API
 * stays a local function call either way.
 */

#include "fan.h"
#include "fan_ops.h"
#include "fan_ipc.h"
#include "mk.h"
#include "oa_fan_app.generated.h"

#define OA_FAN_WEAK __attribute__((weak))
#define FAN_CLIENT_HANDLES 8

typedef struct {
    int used;
    int binding;
    const oa_fan_ops_t *ops;
    int instance;
    int endpoint;
    int remote_dev;
} fan_handle_t;

static fan_handle_t g_handles[FAN_CLIENT_HANDLES];
static int g_fan_call_ep;

static int fan_text_same(const char *a, const char *b) {
    if (!a || !b) {
        return a == b;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static long fan_call(mk_msg_t *msg) {
    if (!msg || g_fan_call_ep <= 0) {
        return FAN_IPC_INVALID;
    }
    return mk_ipc_call(g_fan_call_ep, msg);
}

#include "fan_ipc_client.generated.h"

static const oa_fan_device_t *fan_device_by_name(const char *name) {
    const oa_fan_app_config_t *cfg = &g_oa_fan_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    if (name && name[0]) {
        for (unsigned long i = 0; i < cfg->device_count; i++) {
            if (fan_text_same(cfg->devices[i].name, name)) {
                return &cfg->devices[i];
            }
        }
    }
    return &cfg->devices[0];
}

static int fan_device_endpoint(const oa_fan_device_t *device) {
    if (!device) {
        return FAN_IPC_NO_DEVICE;
    }
    if (device->endpoint > 0) {
        return device->endpoint;
    }
    if (device->service) {
        service_cap_handle_t cap;
        int rc = oa_service_cap_request(device->service, 1, 0, &cap);
        if (rc == 0 && cap.binding == SERVICE_BINDING_IPC &&
            cap.endpoint > 0 && cap.cap != 0) {
            return cap.endpoint;
        }
    }
    return FAN_IPC_NO_DEVICE;
}

static fan_handle_t *fan_handle_get(int dev) {
    if (dev < 0 || dev >= FAN_CLIENT_HANDLES || !g_handles[dev].used) {
        return 0;
    }
    return &g_handles[dev];
}

static int fan_handle_alloc(void) {
    for (int i = 0; i < FAN_CLIENT_HANDLES; i++) {
        if (!g_handles[i].used) {
            return i;
        }
    }
    return FAN_IPC_NO_MEMORY;
}

OA_FAN_WEAK int fan_open(const char *name) {
    const oa_fan_device_t *device = fan_device_by_name(name);
    if (!device) {
        return FAN_IPC_NO_DEVICE;
    }
    int slot = fan_handle_alloc();
    if (slot < 0) {
        return slot;
    }
    fan_handle_t *h = &g_handles[slot];
    memset(h, 0, sizeof(*h));
    h->endpoint = -1;
    if (device->binding == OA_FAN_BINDING_DIRECT) {
        if (!device->ops || !device->ops->init) {
            return -22;
        }
        int rc = device->ops->init(device->instance);
        if (rc != 0) {
            return rc;
        }
        h->used = 1;
        h->binding = OA_FAN_BINDING_DIRECT;
        h->ops = device->ops;
        h->instance = device->instance;
        return slot;
    }
    int ep = fan_device_endpoint(device);
    if (ep <= 0) {
        return ep;
    }
    g_fan_call_ep = ep;
    long remote = fan_ipc_open(name ? name : "");
    if (remote < 0) {
        return (int)remote;
    }
    h->used = 1;
    h->binding = OA_FAN_BINDING_IPC;
    h->endpoint = ep;
    h->remote_dev = (int)remote;
    return slot;
}

OA_FAN_WEAK int fan_close(int dev) {
    fan_handle_t *h = fan_handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_FAN_BINDING_IPC) {
        g_fan_call_ep = h->endpoint;
        long rc = fan_ipc_close(h->remote_dev);
        if (rc < 0) {
            return (int)rc;
        }
    }
    memset(h, 0, sizeof(*h));
    return 0;
}

OA_FAN_WEAK int fan_set_level(int dev, unsigned int level) {
    fan_handle_t *h = fan_handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_FAN_BINDING_DIRECT) {
        return h->ops && h->ops->set_level
                   ? h->ops->set_level(h->instance, level)
                   : -22;
    }
    g_fan_call_ep = h->endpoint;
    long rc = fan_ipc_set_level(h->remote_dev, level);
    return rc < 0 ? (int)rc : (int)rc;
}

OA_FAN_WEAK int fan_get_level(int dev, unsigned int *level) {
    fan_handle_t *h = fan_handle_get(dev);
    if (!h || !level) {
        return -22;
    }
    if (h->binding == OA_FAN_BINDING_DIRECT) {
        return h->ops && h->ops->get_level
                   ? h->ops->get_level(h->instance, level)
                   : -22;
    }
    g_fan_call_ep = h->endpoint;
    long rc = fan_ipc_get_level(h->remote_dev);
    if (rc < 0) {
        return (int)rc;
    }
    *level = (unsigned int)rc;
    return 0;
}

OA_FAN_WEAK int fan_get_temp(int dev, int *milli_celsius) {
    fan_handle_t *h = fan_handle_get(dev);
    if (!h || !milli_celsius) {
        return -22;
    }
    if (h->binding == OA_FAN_BINDING_DIRECT) {
        return h->ops && h->ops->temp
                   ? h->ops->temp(h->instance, milli_celsius)
                   : -22;
    }
    g_fan_call_ep = h->endpoint;
    long rc = fan_ipc_get_temp(h->remote_dev);
    if (rc < 0) {
        return (int)rc;
    }
    *milli_celsius = (int)rc;
    return 0;
}
