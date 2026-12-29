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
#include "gpu_client.h"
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
    if (device->service) {
        service_cap_handle_t cap;
        int rc = oa_service_cap_request(device->service, 1, 0, &cap);
        if (rc == 0 && cap.binding == SERVICE_BINDING_IPC &&
            cap.endpoint > 0 && cap.cap != 0) {
            return cap.endpoint;
        }
    }
    if (device->endpoint > 0) {
        return device->endpoint;
    }
    return GPU_IPC_NO_DEVICE;
}

static gpu_handle_t *gpu_handle_get(int dev) {
    if (dev < 0 || dev >= GPU_CLIENT_HANDLES || !g_handles[dev].used) {
        return 0;
    }
    return &g_handles[dev];
}

int gpu_client_binding_get(int dev, gpu_client_binding_t *out) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h || !out) {
        return -22;
    }
    out->binding = h->binding;
    out->ops = h->ops;
    out->instance = h->instance;
    out->endpoint = h->endpoint;
    out->remote_dev = h->remote_dev;
    return 0;
}

static int gpu_handle_alloc(void) {
    for (int i = 0; i < GPU_CLIENT_HANDLES; i++) {
        if (!g_handles[i].used) {
            return i;
        }
    }
    return GPU_IPC_NO_MEMORY;
}

/* Optional service discovery for processes that did not declare gpu.v1 in
 * their assembly bindings (for example the desktop compositor).  Profiles
 * without a gpu service simply get GPU_IPC_NO_DEVICE and fall back. */
static int gpu_optional_endpoint(const char *name) {
    if (name && name[0] && !gpu_text_same(name, "gpu") &&
        !gpu_text_same(name, "gpu0")) {
        return 0;
    }
    service_cap_handle_t cap;
    int rc = oa_service_cap_request("gpu", 1, 0, &cap);
    if (rc == 0 && cap.binding == SERVICE_BINDING_IPC && cap.endpoint > 0 &&
        cap.cap != 0) {
        return cap.endpoint;
    }
    return 0;
}

OA_GPU_WEAK int gpu_open(const char *name) {
    const oa_gpu_device_t *device = gpu_device_by_name(name);
    if (!device) {
        int ep = gpu_optional_endpoint(name);
        if (ep <= 0) {
            return GPU_IPC_NO_DEVICE;
        }
        int slot = gpu_handle_alloc();
        if (slot < 0) {
            return slot;
        }
        gpu_handle_t *h = &g_handles[slot];
        memset(h, 0, sizeof(*h));
        h->endpoint = ep;
        g_gpu_call_ep = ep;
        long remote = gpu_ipc_open(name ? name : "");
        if (remote < 0) {
            return (int)remote;
        }
        h->used = 1;
        h->binding = OA_GPU_BINDING_IPC;
        h->remote_dev = (int)remote;
        return slot;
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
    int rc = 0;
    if (h->binding == OA_GPU_BINDING_IPC) {
        g_gpu_call_ep = h->endpoint;
        long close_rc = gpu_ipc_close(h->remote_dev);
        if (close_rc < 0) {
            rc = (int)close_rc;
        }
    }
    /* The local slot must be reusable even when the service is gone or its
     * endpoint capability has been revoked. */
    memset(h, 0, sizeof(*h));
    return rc;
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

static int gpu_pack_surface(const gpu_surface_t *s, unsigned long long *phys,
                            unsigned long long *geom,
                            unsigned long long *sf) {
    if (!s || !phys || !geom || !sf || s->width == 0 || s->height == 0 ||
        s->stride == 0 || s->phys == 0 || s->format == 0 ||
        s->width > GPU_COMP_MAX_DIM || s->height > GPU_COMP_MAX_DIM) {
        return -22;
    }
    *phys = s->phys;
    *geom = GPU_IPC_GEOM_PACK(s->width, s->height);
    *sf = GPU_IPC_SF_PACK(s->stride, s->format);
    return 0;
}

static int gpu_pack_rect(const gpu_rect_t *r, unsigned long long *out) {
    if (!r || !out || r->width == 0 || r->height == 0 ||
        r->x > GPU_IPC_RECT_MAX || r->y > GPU_IPC_RECT_MAX ||
        r->width > GPU_IPC_RECT_MAX || r->height > GPU_IPC_RECT_MAX) {
        return -22;
    }
    *out = GPU_IPC_RECT_PACK(r->x, r->y, r->width, r->height);
    return 0;
}

OA_GPU_WEAK int gpu_comp_caps(int dev, gpu_comp_caps_t *out) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h || !out) {
        return -22;
    }
    if (h->binding == OA_GPU_BINDING_DIRECT) {
        return h->ops && h->ops->comp && h->ops->comp->caps
                   ? h->ops->comp->caps(h->instance, out)
                   : -95;
    }
    mk_msg_t msg;
    gpu_ipc_encode_comp_caps(&msg, h->remote_dev);
    g_gpu_call_ep = h->endpoint;
    long rc = gpu_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    out->flags = (unsigned int)msg.words[0];
    out->formats = (unsigned int)msg.words[1];
    out->max_width = (unsigned int)msg.words[2];
    out->max_height = (unsigned int)msg.words[3];
    out->align = (unsigned int)msg.words[4];
    out->reserved = (unsigned int)msg.words[5];
    return 0;
}

OA_GPU_WEAK int gpu_comp_fill(int dev, const gpu_surface_t *dst,
                              const gpu_rect_t *rect, unsigned int color) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h || !dst || !rect) {
        return -22;
    }
    if (h->binding == OA_GPU_BINDING_DIRECT) {
        return h->ops && h->ops->comp && h->ops->comp->fill
                   ? h->ops->comp->fill(h->instance, dst, rect, color)
                   : -95;
    }
    unsigned long long phys, geom, sf, r;
    if (gpu_pack_surface(dst, &phys, &geom, &sf) != 0 ||
        gpu_pack_rect(rect, &r) != 0) {
        return -22;
    }
    g_gpu_call_ep = h->endpoint;
    long rc = gpu_ipc_comp_fill(h->remote_dev, phys, geom, sf, r, color);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_WEAK int gpu_comp_blit(int dev, const gpu_surface_t *src,
                              const gpu_rect_t *src_rect,
                              const gpu_surface_t *dst,
                              const gpu_rect_t *dst_rect,
                              unsigned int flags) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h || !src || !src_rect || !dst || !dst_rect) {
        return -22;
    }
    if (flags &
        ~(GPU_BLIT_ALPHA | GPU_BLIT_BILINEAR | GPU_BLIT_ROT_MASK)) {
        return -22;
    }
    unsigned int rot = flags & GPU_BLIT_ROT_MASK;
    if (rot != 0 && (rot & (rot - 1U)) != 0) {
        return -22;
    }
    if (h->binding == OA_GPU_BINDING_DIRECT) {
        return h->ops && h->ops->comp && h->ops->comp->blit
                   ? h->ops->comp->blit(h->instance, src, src_rect, dst,
                                        dst_rect, flags)
                   : -95;
    }
    unsigned long long src_phys, src_geom, src_sf, sr;
    unsigned long long dst_phys, dst_geom, dst_sf, dr;
    if (gpu_pack_surface(src, &src_phys, &src_geom, &src_sf) != 0 ||
        gpu_pack_rect(src_rect, &sr) != 0 ||
        gpu_pack_surface(dst, &dst_phys, &dst_geom, &dst_sf) != 0 ||
        gpu_pack_rect(dst_rect, &dr) != 0) {
        return -22;
    }
    g_gpu_call_ep = h->endpoint;
    long rc = gpu_ipc_comp_blit(h->remote_dev, src_phys, src_geom, src_sf,
                                sr, dst_phys, dst_geom, dst_sf, dr, flags);
    return rc < 0 ? (int)rc : 0;
}

OA_GPU_WEAK int gpu_comp_sync(int dev) {
    gpu_handle_t *h = gpu_handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_GPU_BINDING_DIRECT) {
        return h->ops && h->ops->comp && h->ops->comp->sync
                   ? h->ops->comp->sync(h->instance)
                   : -95;
    }
    g_gpu_call_ep = h->endpoint;
    long rc = gpu_ipc_comp_sync(h->remote_dev);
    return rc < 0 ? (int)rc : 0;
}
