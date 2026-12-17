/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * display.v1 user-space client.  The per-process generated device table
 * (oa_display_app.generated.h) selects either a direct oa_display_ops_t
 * implementation or an IPC endpoint for the display service.  The public
 * display_* API stays a local function call either way.
 */

#include "display.h"
#include "display_ops.h"
#include "display_ipc.h"
#include "mk.h"
#include "oa_display_app.generated.h"

#define OA_DISPLAY_WEAK __attribute__((weak))
#define DISPLAY_CLIENT_HANDLES 8

typedef struct {
    int used;
    int binding;
    const oa_display_ops_t *ops;
    int instance;
    int endpoint;
    int remote_dev;
} display_handle_t;

static display_handle_t g_handles[DISPLAY_CLIENT_HANDLES];
static int g_call_ep;

static int text_same(const char *a, const char *b) {
    if (!a || !b) {
        return a == b;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static long display_call(mk_msg_t *msg) {
    if (!msg || g_call_ep <= 0) {
        return DISPLAY_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_call_ep, msg);
}

#include "display_ipc_client.generated.h"

static const oa_display_device_t *display_device_by_name(const char *name) {
    const oa_display_app_config_t *cfg = &g_oa_display_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    if (name && name[0]) {
        for (unsigned long i = 0; i < cfg->device_count; i++) {
            if (text_same(cfg->devices[i].name, name)) {
                return &cfg->devices[i];
            }
        }
    }
    return &cfg->devices[0];
}

static int display_device_endpoint(const oa_display_device_t *device) {
    if (!device) {
        return DISPLAY_IPC_NO_DEVICE;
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
    return DISPLAY_IPC_NO_DEVICE;
}

static display_handle_t *handle_get(int dev) {
    if (dev < 0 || dev >= DISPLAY_CLIENT_HANDLES || !g_handles[dev].used) {
        return 0;
    }
    return &g_handles[dev];
}

static int handle_alloc(void) {
    for (int i = 0; i < DISPLAY_CLIENT_HANDLES; i++) {
        if (!g_handles[i].used) {
            return i;
        }
    }
    return -12;
}

OA_DISPLAY_WEAK int display_open(const char *name) {
    const oa_display_device_t *device = display_device_by_name(name);
    if (!device) {
        return DISPLAY_IPC_NO_DEVICE;
    }
    int slot = handle_alloc();
    if (slot < 0) {
        return slot;
    }
    display_handle_t *h = &g_handles[slot];
    memset(h, 0, sizeof(*h));
    h->endpoint = -1;
    if (device->binding == OA_DISPLAY_BINDING_DIRECT) {
        if (!device->ops || !device->ops->init) {
            return -22;
        }
        if (device->ops->init(device->instance) != 0) {
            return -2;
        }
        h->used = 1;
        h->binding = OA_DISPLAY_BINDING_DIRECT;
        h->ops = device->ops;
        h->instance = device->instance;
        return slot;
    }
    int ep = display_device_endpoint(device);
    if (ep <= 0) {
        return ep;
    }
    g_call_ep = ep;
    long remote = display_ipc_open(name ? name : "");
    if (remote < 0) {
        return (int)remote;
    }
    h->used = 1;
    h->binding = OA_DISPLAY_BINDING_IPC;
    h->endpoint = ep;
    h->remote_dev = (int)remote;
    return slot;
}

OA_DISPLAY_WEAK int display_close(int dev) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_DISPLAY_BINDING_IPC) {
        g_call_ep = h->endpoint;
        long rc = display_ipc_close(h->remote_dev);
        if (rc < 0) {
            return (int)rc;
        }
    }
    memset(h, 0, sizeof(*h));
    return 0;
}

OA_DISPLAY_WEAK int display_info(int dev, display_info_t *out) {
    display_handle_t *h = handle_get(dev);
    if (!h || !out) {
        return -22;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->info
                   ? h->ops->info(h->instance, out)
                   : -22;
    }
    mk_msg_t msg;
    display_ipc_encode_info(&msg, h->remote_dev);
    g_call_ep = h->endpoint;
    long rc = display_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    out->width = (unsigned int)msg.words[0];
    out->height = (unsigned int)msg.words[1];
    out->bpp = (unsigned int)msg.words[2];
    out->pitch = (unsigned int)msg.words[3];
    out->format = (unsigned int)msg.words[4];
    out->fb_phys = DISPLAY_IPC_INFO_FB_PHYS(msg.words[5]);
    out->fb_size = DISPLAY_IPC_INFO_FB_SIZE(msg.words[5]);
    return 0;
}

OA_DISPLAY_WEAK int display_set_mode(int dev, unsigned int width,
                                     unsigned int height,
                                     unsigned int bpp) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->set_mode
                   ? h->ops->set_mode(h->instance, width, height, bpp)
                   : -22;
    }
    g_call_ep = h->endpoint;
    return (int)display_ipc_set_mode(h->remote_dev, width, height, bpp);
}

OA_DISPLAY_WEAK int display_fill(int dev, unsigned int rgb888) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->fill
                   ? h->ops->fill(h->instance, rgb888)
                   : -22;
    }
    g_call_ep = h->endpoint;
    return (int)display_ipc_fill(h->remote_dev, rgb888);
}

OA_DISPLAY_WEAK int display_flush(int dev) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->flush
                   ? h->ops->flush(h->instance)
                   : -22;
    }
    g_call_ep = h->endpoint;
    return (int)display_ipc_flush(h->remote_dev);
}
