/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu.v1 user-space client.  The per-process generated device table
 * (oa_gpu_app.generated.h) selects either a direct oa_gpu_ops_t
 * implementation or the gpu service IPC endpoint.  The public gpu_* API
 * stays a local function call either way.
 */

#include "gpu.h"
#include "gpu_ops.h"
#include "gpu_ipc.h"
#include "mk.h"
#include "oa_gpu_app.generated.h"

#define OA_GPU_WEAK __attribute__((weak))
#define GPU_CLIENT_HANDLES 8

typedef struct {
    int used;
    int binding;
    const oa_gpu_ops_t *ops;
    int instance;
    int endpoint;
    int remote_dev;
} gpu_handle_t;

static gpu_handle_t g_handles[GPU_CLIENT_HANDLES];
static int g_gpu_call_ep;

static int gpu_text_same(const char *a, const char *b) {
    if (!a || !b) {
        return a == b;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static long gpu_call(mk_msg_t *msg) {
    if (!msg || g_gpu_call_ep <= 0) {
        return GPU_IPC_INVALID;
    }
    return mk_ipc_call(g_gpu_call_ep, msg);
}

#include "gpu_ipc_client.generated.h"

static const oa_gpu_device_t *gpu_device_by_name(const char *name) {
    const oa_gpu_app_config_t *cfg = &g_oa_gpu_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    if (name && name[0]) {
        for (unsigned long i = 0; i < cfg->device_count; i++) {
            if (gpu_text_same(cfg->devices[i].name, name)) {
                return &cfg->devices[i];
            }
        }
    }
    return &cfg->devices[0];
}

static int gpu_device_endpoint(const oa_gpu_device_t *device) {
    if (!device) {
        return GPU_IPC_NO_DEVICE;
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
    return GPU_IPC_NO_DEVICE;
}

static gpu_handle_t *gpu_handle_get(int dev) {
    if (dev < 0 || dev >= GPU_CLIENT_HANDLES || !g_handles[dev].used) {
        return 0;
    }
    return &g_handles[dev];
}

static int gpu_handle_alloc(void) {
    for (int i = 0; i < GPU_CLIENT_HANDLES; i++) {
        if (!g_handles[i].used) {
            return i;
        }
    }
    return GPU_IPC_NO_MEMORY;
}

OA_GPU_WEAK int gpu_open(const char *name) {
    const oa_gpu_device_t *device = gpu_device_by_name(name);
    if (!device) {
        return GPU_IPC_NO_DEVICE;
    }
    int slot = gpu_handle_alloc();
    if (slot < 0) {
        return slot;
    }
    gpu_handle_t *h = &g_handles[slot];
    memset(h, 0, sizeof(*h));
    h->endpoint = -1;
    if (device->binding == OA_GPU_BINDING_DIRECT) {
        if (!device->ops || !device->ops->init) {
            return -22;
        }
        int rc = device->ops->init(device->instance);
        if (rc != 0) {
            return rc;
        }
        h->used = 1;
        h->binding = OA_GPU_BINDING_DIRECT;
        h->ops = device->ops;
        h->instance = device->instance;
        return slot;
    }
    int ep = gpu_device_endpoint(device);
    if (ep <= 0) {
        return ep;
    }
    g_gpu_call_ep = ep;
    long remote = gpu_ipc_open(name ? name : "");
    if (remote < 0) {
        return (int)remote;
    }
    h->used = 1;
    h->binding = OA_GPU_BINDING_IPC;
    h->endpoint = ep;
    h->remote_dev = (int)remote;
    return slot;
}

OA_GPU_WEAK int gpu_close(int dev) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_GPU_BINDING_IPC) {
        g_gpu_call_ep = h->endpoint;
        long rc = gpu_ipc_close(h->remote_dev);
        if (rc < 0) {
            return (int)rc;
        }
    }
    memset(h, 0, sizeof(*h));
    return 0;
}

OA_GPU_WEAK int gpu_info(int dev, gpu_info_t *out) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h || !out) {
        return -22;
    }
    if (h->binding == OA_GPU_BINDING_DIRECT) {
        return h->ops && h->ops->info ? h->ops->info(h->instance, out) : -22;
    }
    mk_msg_t msg;
    gpu_ipc_encode_info(&msg, h->remote_dev);
    g_gpu_call_ep = h->endpoint;
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    out->chip_id = (unsigned int)msg.words[0];
    out->power_state = (unsigned int)msg.words[1];
    out->gmu_rcg_cfg = (unsigned int)msg.words[2];
    out->hub_rcg_cfg = (unsigned int)msg.words[3];
    out->cx_gdsc = (unsigned int)msg.words[4];
    out->cx_gdsc_hw = (unsigned int)msg.words[5];
    return 0;
}
