/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * net.v1 user-space client.  The per-process generated device table
 * (oa_net_app.generated.h) selects a direct oa_net_ops_t implementation or
 * the net service IPC endpoint.  IPC clients attach one 4 KiB SHM page for
 * raw frame transfers and info/stats arrays.
 */

#include "net.h"
#include "net_ops.h"
#include "net_ipc.h"
#include "mk.h"
#include "oa_net_app.generated.h"

#define OA_NET_WEAK __attribute__((weak))
#define NET_CLIENT_HANDLES 4

typedef struct {
    int used;
    int binding;
    const oa_net_ops_t *ops;
    int instance;
    int endpoint;
    int remote_dev;
} net_handle_t;

static net_handle_t g_handles[NET_CLIENT_HANDLES];
static int g_call_ep;
static long g_shm_id;
static unsigned char *g_shm_page;
static int g_shm_ready;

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

static long net_call(mk_msg_t *msg) {
    if (!msg || g_call_ep <= 0) {
        return NET_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_call_ep, msg);
}

#include "net_ipc_client.generated.h"

static const oa_net_device_t *net_device_by_name(const char *name) {
    const oa_net_app_config_t *cfg = &g_oa_net_app_config;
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

static int net_device_endpoint(const oa_net_device_t *device) {
    if (!device) {
        return NET_IPC_NO_DEVICE;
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
    return NET_IPC_NO_DEVICE;
}

static net_handle_t *handle_get(int dev) {
    if (dev < 0 || dev >= NET_CLIENT_HANDLES || !g_handles[dev].used) {
        return 0;
    }
    return &g_handles[dev];
}

static int handle_alloc(void) {
    for (int i = 0; i < NET_CLIENT_HANDLES; i++) {
        if (!g_handles[i].used) {
            return i;
        }
    }
    return -12;
}

static int net_ensure_shm(int ep) {
    if (g_shm_ready && g_shm_page) {
        return 0;
    }
    g_shm_id = mk_shm_create(NET_IPC_SHM_SIZE, MK_SHM_READ | MK_SHM_WRITE);
    if (g_shm_id <= 0) {
        return NET_IPC_NO_MEMORY;
    }
    long mapped = mk_shm_map(g_shm_id, 0, MK_SHM_READ | MK_SHM_WRITE);
    if (mapped <= 0) {
        return NET_IPC_NO_MEMORY;
    }
    g_shm_page = (unsigned char *)(unsigned long)mapped;
    long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)g_shm_id);
    if (token <= 0) {
        return NET_IPC_NO_MEMORY;
    }
    g_call_ep = ep;
    long rc = net_ipc_attach(NET_IPC_MAGIC, NET_IPC_VERSION,
                             (unsigned int)token);
    if (rc < 0) {
        return (int)rc;
    }
    g_shm_ready = 1;
    return 0;
}

OA_NET_WEAK int net_open(const char *name) {
    const oa_net_device_t *device = net_device_by_name(name);
    if (!device) {
        return NET_IPC_NO_DEVICE;
    }
    int slot = handle_alloc();
    if (slot < 0) {
        return slot;
    }
    net_handle_t *h = &g_handles[slot];
    memset(h, 0, sizeof(*h));
    h->endpoint = -1;
    if (device->binding == OA_NET_BINDING_DIRECT) {
        if (!device->ops || !device->ops->init) {
            return -22;
        }
        if (device->ops->init(device->instance) != 0) {
            return -2;
        }
        h->used = 1;
        h->binding = OA_NET_BINDING_DIRECT;
        h->ops = device->ops;
        h->instance = device->instance;
        return slot;
    }
    int ep = net_device_endpoint(device);
    if (ep <= 0) {
        return ep;
    }
    g_call_ep = ep;
    long remote = net_ipc_open(name ? name : "");
    if (remote < 0) {
        return (int)remote;
    }
    int rc = net_ensure_shm(ep);
    if (rc != 0) {
        g_call_ep = ep;
        (void)net_ipc_close((int)remote);
        return rc;
    }
    h->used = 1;
    h->binding = OA_NET_BINDING_IPC;
    h->endpoint = ep;
    h->remote_dev = (int)remote;
    return slot;
}

OA_NET_WEAK int net_close(int dev) {
    net_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_IPC) {
        g_call_ep = h->endpoint;
        long rc = net_ipc_close(h->remote_dev);
        if (rc < 0) {
            return (int)rc;
        }
    }
    memset(h, 0, sizeof(*h));
    return 0;
}

OA_NET_WEAK int net_mac(int dev, unsigned char *buf) {
    net_handle_t *h = handle_get(dev);
    if (!h || !buf) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_DIRECT) {
        return h->ops && h->ops->mac ? h->ops->mac(h->instance, buf) : -22;
    }
    g_call_ep = h->endpoint;
    long packed = net_ipc_mac(h->remote_dev);
    if (packed < 0) {
        return (int)packed;
    }
    for (int i = 0; i < 6; i++) {
        buf[i] = (unsigned char)((packed >> (8 * i)) & 0xff);
    }
    return 0;
}

OA_NET_WEAK int net_link(int dev, unsigned int *speed_mbps,
                         unsigned int *duplex) {
    net_handle_t *h = handle_get(dev);
    if (!h) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_DIRECT) {
        return h->ops && h->ops->link
                   ? h->ops->link(h->instance, speed_mbps, duplex)
                   : -22;
    }
    mk_msg_t msg;
    net_ipc_encode_link(&msg, h->remote_dev);
    g_call_ep = h->endpoint;
    long rc = net_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    if (speed_mbps) {
        *speed_mbps = (unsigned int)msg.words[1];
    }
    if (duplex) {
        *duplex = (unsigned int)msg.words[2];
    }
    return (int)msg.words[0];
}

OA_NET_WEAK int net_info(int dev, unsigned int *info, unsigned int count) {
    net_handle_t *h = handle_get(dev);
    if (!h || (!info && count != 0)) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_DIRECT) {
        return h->ops && h->ops->info
                   ? h->ops->info(h->instance, info, count)
                   : -22;
    }
    if (!g_shm_page) {
        return NET_IPC_NO_MEMORY;
    }
    mk_msg_t msg;
    net_ipc_encode_info(&msg, h->remote_dev, (unsigned long)count);
    g_call_ep = h->endpoint;
    long rc = net_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    unsigned int n = (unsigned int)msg.words[0];
    if (n > count) {
        n = count;
    }
    if (n > NET_IPC_SHM_SIZE / sizeof(unsigned int)) {
        n = NET_IPC_SHM_SIZE / sizeof(unsigned int);
    }
    const unsigned int *src = (const unsigned int *)g_shm_page;
    for (unsigned int i = 0; i < n; i++) {
        info[i] = src[i];
    }
    return (int)n;
}

OA_NET_WEAK int net_stats(int dev, unsigned int *stats, unsigned int count) {
    net_handle_t *h = handle_get(dev);
    if (!h || (!stats && count != 0)) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_DIRECT) {
        return h->ops && h->ops->stats
                   ? h->ops->stats(h->instance, stats, count)
                   : -22;
    }
    if (!g_shm_page) {
        return NET_IPC_NO_MEMORY;
    }
    mk_msg_t msg;
    net_ipc_encode_stats(&msg, h->remote_dev, (unsigned long)count);
    g_call_ep = h->endpoint;
    long rc = net_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    unsigned int n = (unsigned int)msg.words[0];
    if (n > count) {
        n = count;
    }
    if (n > NET_IPC_SHM_SIZE / sizeof(unsigned int)) {
        n = NET_IPC_SHM_SIZE / sizeof(unsigned int);
    }
    const unsigned int *src = (const unsigned int *)g_shm_page;
    for (unsigned int i = 0; i < n; i++) {
        stats[i] = src[i];
    }
    return (int)n;
}

OA_NET_WEAK int net_read(int dev, unsigned char *buf, unsigned int len) {
    net_handle_t *h = handle_get(dev);
    if (!h || !buf || len == 0) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_DIRECT) {
        return h->ops && h->ops->read
                   ? h->ops->read(h->instance, buf, len)
                   : -22;
    }
    if (!g_shm_page) {
        return NET_IPC_NO_MEMORY;
    }
    if (len > NET_IPC_SHM_SIZE) {
        len = NET_IPC_SHM_SIZE;
    }
    mk_msg_t msg;
    net_ipc_encode_read(&msg, h->remote_dev, (unsigned long)len);
    g_call_ep = h->endpoint;
    long rc = net_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    unsigned int n = (unsigned int)msg.words[0];
    if (n > len) {
        n = len;
    }
    if (n != 0) {
        memcpy(buf, g_shm_page, n);
    }
    return (int)n;
}

OA_NET_WEAK int net_write(int dev, const unsigned char *buf,
                          unsigned int len) {
    net_handle_t *h = handle_get(dev);
    if (!h || !buf || len == 0) {
        return -22;
    }
    if (h->binding == OA_NET_BINDING_DIRECT) {
        return h->ops && h->ops->write
                   ? h->ops->write(h->instance, buf, len)
                   : -22;
    }
    if (!g_shm_page) {
        return NET_IPC_NO_MEMORY;
    }
    if (len > NET_IPC_SHM_SIZE) {
        len = NET_IPC_SHM_SIZE;
    }
    memcpy(g_shm_page, buf, len);
    mk_msg_t msg;
    net_ipc_encode_write(&msg, h->remote_dev, (unsigned long)len);
    g_call_ep = h->endpoint;
    long rc = net_call(&msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }
    return (int)msg.words[0];
}
