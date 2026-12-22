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
#include "oa_config.h"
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
    unsigned char *fb;
    unsigned long map_base;
    unsigned long map_size;
    int fb_noncache;
    display_info_t info;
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

static void handle_unmap(display_handle_t *h) {
    if (!h || !h->map_base) {
        return;
    }
    (void)mk_unmap_phys(h->map_base, h->map_size);
    h->map_base = 0;
    h->map_size = 0;
    h->fb = 0;
    h->fb_noncache = 0;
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
    int config_width = oa_instance_config_get_int(device->name, "width", 0);
    int config_height = oa_instance_config_get_int(device->name, "height", 0);
    int config_bpp = oa_instance_config_get_int(device->name, "bpp", 32);
    if (device->binding == OA_DISPLAY_BINDING_DIRECT) {
        if (!device->ops || !device->ops->init) {
            return -22;
        }
        if (device->ops->init(device->instance) != 0) {
            return -2;
        }
        if (config_width > 0 && config_height > 0) {
            if (!device->ops->set_mode) {
                return -22;
            }
            int rc = device->ops->set_mode(device->instance,
                                          (unsigned int)config_width,
                                          (unsigned int)config_height,
                                          (unsigned int)config_bpp);
            if (rc != 0) {
                return rc < 0 ? rc : -22;
            }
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
    if (config_width > 0 && config_height > 0) {
        long rc = display_ipc_set_mode((int)remote,
                                       (unsigned int)config_width,
                                       (unsigned int)config_height,
                                       (unsigned int)config_bpp);
        if (rc < 0) {
            (void)display_ipc_close((int)remote);
            return (int)rc;
        }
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
    handle_unmap(h);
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

OA_DISPLAY_WEAK void *display_map(int dev, unsigned long *size) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return 0;
    }
    if (h->fb) {
        if (size) {
            *size = h->info.fb_size;
        }
        return (void *)h->fb;
    }
    display_info_t info;
    if (display_info(dev, &info) != 0 || info.fb_phys == 0 ||
        info.fb_size == 0) {
        return 0;
    }
    unsigned long map_pa = (unsigned long)info.fb_phys & ~0xFFFUL;
    unsigned long map_off = (unsigned long)info.fb_phys & 0xFFFUL;
    unsigned long map_size =
        ((unsigned long)info.fb_size + map_off + 0xFFFUL) & ~0xFFFUL;
    if (map_pa == 0 || map_size == 0) {
        return 0;
    }
    /* Framebuffers are DRAM: writes must reach DRAM without lingering in
     * the CPU D-cache, but the mapping must still allow unaligned accesses
     * because compiler-vectorized pixel loops can emit 16-byte stores at
     * 4-byte-aligned scanline offsets.  Normal non-cacheable memory gives
     * both properties (Device memory faults on those unaligned stores). */
    long mapped = mk_map_noncache(map_pa, map_size);
    int noncache = mapped > 0;
    if (mapped <= 0) {
        mapped = mk_map_phys(map_pa, map_size);
    }
    if (mapped <= 0) {
        return 0;
    }
    h->map_base = (unsigned long)mapped;
    h->map_size = map_size;
    h->fb = (unsigned char *)((unsigned long)mapped + map_off);
    h->fb_noncache = noncache;
    h->info = info;
    if (size) {
        *size = info.fb_size;
    }
    return (void *)h->fb;
}

OA_DISPLAY_WEAK int display_unmap(int dev) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    handle_unmap(h);
    return 0;
}

OA_DISPLAY_WEAK int display_set_mode(int dev, unsigned int width,
                                     unsigned int height,
                                     unsigned int bpp) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    int rc;
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        rc = h->ops && h->ops->set_mode
                 ? h->ops->set_mode(h->instance, width, height, bpp)
                 : -22;
    } else {
        g_call_ep = h->endpoint;
        rc = (int)display_ipc_set_mode(h->remote_dev, width, height, bpp);
    }
    if (rc == 0) {
        handle_unmap(h);
    }
    return rc;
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

OA_DISPLAY_WEAK int display_fill_rect(int dev, unsigned int x,
                                      unsigned int y, unsigned int width,
                                      unsigned int height,
                                      unsigned int rgb888) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->fill_rect
                   ? h->ops->fill_rect(h->instance, x, y, width, height,
                                       rgb888)
                   : -22;
    }
    g_call_ep = h->endpoint;
    return (int)display_ipc_fill_rect(h->remote_dev, x, y, width, height,
                                      rgb888);
}

OA_DISPLAY_WEAK int display_flush(int dev) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->fb) {
        if (h->fb_noncache) {
            /* Non-cacheable framebuffer stores bypass the D-cache; only the
             * display driver's ordering barrier is required.  Avoid walking
             * millions of cache lines on every present. */
            if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
                return h->ops && h->ops->flush
                           ? h->ops->flush(h->instance)
                           : 0;
            }
            g_call_ep = h->endpoint;
            return (int)display_ipc_flush(h->remote_dev);
        }
        unsigned long long bytes =
            (unsigned long long)h->info.pitch * h->info.height;
        if (h->info.fb_size != 0 && bytes > h->info.fb_size) {
            bytes = h->info.fb_size;
        }
        if (bytes == 0) {
            bytes = h->info.fb_size;
        }
        if (bytes == 0) {
            return 0;
        }
        long rc = mk_cache_flush((unsigned long)h->fb,
                                 (unsigned long)bytes);
        return rc < 0 ? (int)rc : 0;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->flush
                   ? h->ops->flush(h->instance)
                   : -22;
    }
    g_call_ep = h->endpoint;
    return (int)display_ipc_flush(h->remote_dev);
}

OA_DISPLAY_WEAK int display_flush_rect(int dev, unsigned int x,
                                       unsigned int y, unsigned int width,
                                       unsigned int height) {
    display_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->fb) {
        if (width == 0 || height == 0) {
            return -22;
        }
        if (x >= h->info.width || y >= h->info.height) {
            return 0;
        }
        if (width > h->info.width - x) {
            width = h->info.width - x;
        }
        if (height > h->info.height - y) {
            height = h->info.height - y;
        }
        if (h->fb_noncache) {
            if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
                if (h->ops && h->ops->flush_rect) {
                    return h->ops->flush_rect(h->instance, x, y, width,
                                              height);
                }
                return h->ops && h->ops->flush
                           ? h->ops->flush(h->instance)
                           : 0;
            }
            g_call_ep = h->endpoint;
            return (int)display_ipc_flush_rect(h->remote_dev, x, y, width,
                                               height);
        }
        unsigned long long bytes_pp =
            h->info.bpp == 16U ? 2ULL : (h->info.bpp == 24U ? 3ULL : 4ULL);
        unsigned long long start_off =
            (unsigned long long)y * h->info.pitch +
            (unsigned long long)x * bytes_pp;
        unsigned long long end_off =
            (unsigned long long)(y + height - 1U) * h->info.pitch +
            (unsigned long long)(x + width) * bytes_pp;
        if (h->info.fb_size != 0 && end_off > h->info.fb_size) {
            end_off = h->info.fb_size;
        }
        if (end_off <= start_off) {
            return 0;
        }
        long rc = mk_cache_flush((unsigned long)h->fb +
                                     (unsigned long)start_off,
                                 (unsigned long)(end_off - start_off));
        return rc < 0 ? (int)rc : 0;
    }
    if (h->binding == OA_DISPLAY_BINDING_DIRECT) {
        return h->ops && h->ops->flush_rect
                   ? h->ops->flush_rect(h->instance, x, y, width, height)
                   : -22;
    }
    g_call_ep = h->endpoint;
    return (int)display_ipc_flush_rect(h->remote_dev, x, y, width, height);
}
