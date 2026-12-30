/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * User-space block.v1 client.  AssemblyPlan codegen provides one small
 * per-process device table (g_oa_block_app_config) mapping profile instance
 * names to either a direct oa_block_ops_t instance or an IPC endpoint +
 * service-local device_id.  This file owns the process-local integer handle
 * table, per-endpoint SHM sessions and reconnect logic; generated stubs from
 * block.ipc encode request words.
 */

#include "block_ops.h"
#include "block_ipc.h"
#include "mk.h"
#include "oa_block_app.generated.h"

#define BLOCK_SECTOR_SIZE 512UL
#define OA_BLOCK_WEAK __attribute__((weak))
#define BLOCK_CLIENT_HANDLES 8
#define BLOCK_CLIENT_CONNS 4

typedef struct {
    int used;
    int binding;
    const oa_block_ops_t *ops;
    int instance;
    int endpoint;
    int device_id;
    const char *service;
    int conn;
    int capacity_ready;
    unsigned long long capacity;
} block_handle_t;

typedef struct {
    int used;
    int endpoint_hint;
    const char *service;
    int bound_ep;
    unsigned char *page;
    long shm_id;
    unsigned int shm_token;
    unsigned long va;
    int attached;
} block_conn_t;

static block_handle_t g_handles[BLOCK_CLIENT_HANDLES];
static block_conn_t g_conns[BLOCK_CLIENT_CONNS];
static block_conn_t *g_active_conn;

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

static int handle_valid(int dev) {
    return dev >= 0 && dev < BLOCK_CLIENT_HANDLES && g_handles[dev].used;
}

static block_conn_t *conn_for(int endpoint, const char *service) {
    for (int i = 0; i < BLOCK_CLIENT_CONNS; i++) {
        block_conn_t *c = &g_conns[i];
        if (c->used && c->endpoint_hint == endpoint &&
            text_same(c->service, service)) {
            return c;
        }
    }
    for (int i = 0; i < BLOCK_CLIENT_CONNS; i++) {
        block_conn_t *c = &g_conns[i];
        if (!c->used) {
            memset(c, 0, sizeof(*c));
            c->used = 1;
            c->endpoint_hint = endpoint;
            c->service = service;
            return c;
        }
    }
    return 0;
}

static int block_bind_endpoint(block_conn_t *conn) {
    if (!conn) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (conn->endpoint_hint <= 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    long token = mk_cap_token(MK_CAP_OBJ_ENDPOINT,
                              (unsigned int)conn->endpoint_hint);
    if (token > 0) {
        mk_ipc_bind_cap(conn->endpoint_hint, (unsigned int)token);
        conn->bound_ep = conn->endpoint_hint;
        return 0;
    }

    /* After a provider restart the old cap is revoked; fall back to the
     * service registry under the generated provider service name. */
    if (!conn->service) {
        return BLOCK_IPC_NO_DEVICE;
    }
    service_cap_handle_t handle;
    int rc = oa_service_cap_request(conn->service, 1, 0, &handle);
    if (rc < 0) {
        return rc;
    }
    if (handle.binding != SERVICE_BINDING_IPC || handle.endpoint <= 0 ||
        handle.cap == 0) {
        return -95;
    }
    conn->bound_ep = handle.endpoint;
    return 0;
}

static long block_call(mk_msg_t *msg) {
    if (!g_active_conn) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (g_active_conn->bound_ep <= 0) {
        int rc = block_bind_endpoint(g_active_conn);
        if (rc != 0) {
            return rc;
        }
    }
    return mk_ipc_call(g_active_conn->bound_ep, msg);
}

/* Generated from block.ipc: block_ipc_attach/capacity/read/write/flush. */
#include "block_ipc_client.generated.h"

static int block_attach(block_conn_t *conn, int device_id) {
    if (!conn) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (conn->attached) {
        return 0;
    }
    int rc = block_bind_endpoint(conn);
    if (rc != 0) {
        return rc;
    }
    if (conn->shm_id <= 0) {
        conn->shm_id = mk_shm_create(BLOCK_IPC_SHM_SIZE,
                                     MK_SHM_READ | MK_SHM_WRITE);
        if (conn->shm_id <= 0) {
            return BLOCK_IPC_NO_MEMORY;
        }
        long mapped = mk_shm_map(conn->shm_id, 0,
                                 MK_SHM_READ | MK_SHM_WRITE);
        if (mapped <= 0) {
            return BLOCK_IPC_NO_MEMORY;
        }
        conn->va = (unsigned long)mapped;
        conn->page = (unsigned char *)(unsigned long)mapped;
    }
    if (conn->shm_token == 0) {
        long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)conn->shm_id);
        if (token <= 0) {
            return BLOCK_IPC_NO_DEVICE;
        }
        conn->shm_token = (unsigned int)token;
    }
    g_active_conn = conn;
    long capacity = block_ipc_attach(BLOCK_IPC_MAGIC, BLOCK_IPC_VERSION,
                                     (unsigned int)device_id,
                                     conn->shm_token);
    if (capacity < 0) {
        return (int)capacity;
    }
    if (capacity == 0) {
        return BLOCK_IPC_NOT_READY;
    }
    conn->attached = 1;
    return 0;
}

static int block_wait_service_n(block_conn_t *conn, int device_id,
                                int attempts) {
    int rc = BLOCK_IPC_NO_DEVICE;
    for (int i = 0; i < attempts; i++) {
        rc = block_attach(conn, device_id);
        if (rc == 0) {
            return 0;
        }
        if (rc != BLOCK_IPC_NO_DEVICE && rc != MK_EPIPE &&
            rc != MK_EAGAIN && rc != BLOCK_IPC_NO_CLIENT &&
            rc != MK_EINVAL) {
            break;
        }
        mk_sleep(10);
    }
    return rc;
}

static int block_wait_service(block_conn_t *conn, int device_id) {
    return block_wait_service_n(conn, device_id, 300);
}

static int block_ipc_transient(long rc) {
    return rc == MK_EPIPE || rc == MK_EAGAIN || rc == MK_EINVAL ||
           rc == BLOCK_IPC_NO_DEVICE || rc == BLOCK_IPC_NO_CLIENT;
}

static int block_ipc_capacity_retry(block_conn_t *conn, int device_id) {
    g_active_conn = conn;
    long rc = block_ipc_capacity((unsigned int)device_id);
    if (rc <= 0) {
        conn->attached = 0;
        int arc = block_wait_service(conn, device_id);
        if (arc == 0) {
            g_active_conn = conn;
            rc = block_ipc_capacity((unsigned int)device_id);
        }
        if (rc <= 0) {
            return rc < 0 ? (int)rc : BLOCK_IPC_INVALID;
        }
    }
    return (int)rc;
}

static int block_io_retry_read(block_conn_t *conn, int device_id,
                               unsigned long lba, unsigned int count) {
    g_active_conn = conn;
    long rc = block_ipc_read((unsigned int)device_id, lba, count);
    if (rc == 0) {
        return 0;
    }
    /* A media/device error must be propagated immediately; only reconnect and
     * retry once when the IPC session itself was lost. */
    if (!block_ipc_transient(rc)) {
        return (int)rc;
    }
    conn->attached = 0;
    if (block_wait_service_n(conn, device_id, 20) == 0) {
        g_active_conn = conn;
        rc = block_ipc_read((unsigned int)device_id, lba, count);
    }
    return rc == 0 ? 0 : (int)rc;
}

static int block_io_retry_write(block_conn_t *conn, int device_id,
                                unsigned long lba, unsigned int count) {
    g_active_conn = conn;
    long rc = block_ipc_write((unsigned int)device_id, lba, count);
    if (rc == 0) {
        return 0;
    }
    if (!block_ipc_transient(rc)) {
        return (int)rc;
    }
    conn->attached = 0;
    if (block_wait_service_n(conn, device_id, 20) == 0) {
        g_active_conn = conn;
        rc = block_ipc_write((unsigned int)device_id, lba, count);
    }
    return rc == 0 ? 0 : (int)rc;
}

static int block_io_retry_flush(block_conn_t *conn, int device_id) {
    g_active_conn = conn;
    long rc = block_ipc_flush((unsigned int)device_id);
    if (rc == 0) {
        return 0;
    }
    if (!block_ipc_transient(rc)) {
        return (int)rc;
    }
    conn->attached = 0;
    if (block_wait_service_n(conn, device_id, 20) == 0) {
        g_active_conn = conn;
        rc = block_ipc_flush((unsigned int)device_id);
    }
    return rc == 0 ? 0 : (int)rc;
}

static const oa_block_device_t *device_by_name(const char *name) {
    const oa_block_app_config_t *cfg = &g_oa_block_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    if (!name) {
        return &cfg->devices[0];
    }
    for (unsigned long i = 0; i < cfg->device_count; i++) {
        if (text_same(cfg->devices[i].name, name)) {
            return &cfg->devices[i];
        }
    }
    return 0;
}

OA_BLOCK_WEAK int block_open(const char *name) {
    const oa_block_device_t *device = device_by_name(name);
    const oa_block_app_config_t *cfg = &g_oa_block_app_config;
    if (cfg->device_count > 0 && !device) {
        return -2;
    }
    if (!device && name && name[0]) {
        return -2;
    }

    int slot = -1;
    for (int i = 0; i < BLOCK_CLIENT_HANDLES; i++) {
        if (!g_handles[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -12;
    }

    block_handle_t *h = &g_handles[slot];
    memset(h, 0, sizeof(*h));
    if (device && device->binding == OA_BLOCK_BINDING_DIRECT) {
        if (!device->ops || !device->ops->init) {
            return -22;
        }
        if (device->ops->init(device->instance) != 0) {
            return -2;
        }
        h->binding = OA_BLOCK_BINDING_DIRECT;
        h->ops = (const oa_block_ops_t *)device->ops;
        h->instance = device->instance;
        h->conn = -1;
        h->used = 1;
        return slot;
    }

    int endpoint = device ? device->endpoint : (int)MK_EP_BLOCK;
    const char *service = device ? device->service : "block";
    int device_id = device ? device->device_id : 0;
    if (endpoint <= 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    block_conn_t *conn = conn_for(endpoint, service);
    if (!conn) {
        return -12;
    }
    h->binding = OA_BLOCK_BINDING_IPC;
    h->endpoint = endpoint;
    h->device_id = device_id;
    h->service = service;
    h->conn = (int)(conn - g_conns);
    h->used = 1;
    return slot;
}

OA_BLOCK_WEAK int block_close(int dev) {
    if (!handle_valid(dev)) {
        return -22;
    }
    g_handles[dev].used = 0;
    return 0;
}

OA_BLOCK_WEAK unsigned long long block_capacity(int dev) {
    if (!handle_valid(dev)) {
        return 0;
    }
    block_handle_t *h = &g_handles[dev];
    if (!h->capacity_ready) {
        if (h->binding == OA_BLOCK_BINDING_DIRECT) {
            if (!h->ops || !h->ops->capacity) {
                return 0;
            }
            unsigned long long cap = h->ops->capacity(h->instance);
            if (cap == 0) {
                return 0;
            }
            h->capacity = cap;
            h->capacity_ready = 1;
        } else {
            if (h->conn < 0 || h->conn >= BLOCK_CLIENT_CONNS) {
                return 0;
            }
            block_conn_t *conn = &g_conns[h->conn];
            int rc = block_wait_service(conn, h->device_id);
            if (rc != 0) {
                return 0;
            }
            rc = block_ipc_capacity_retry(conn, h->device_id);
            if (rc <= 0) {
                return 0;
            }
            h->capacity = (unsigned long long)rc;
            h->capacity_ready = 1;
        }
    }
    return h->capacity;
}

OA_BLOCK_WEAK int block_read(int dev, unsigned long long lba,
                             unsigned int count, unsigned char *buf) {
    if (!handle_valid(dev) || !buf || count == 0) {
        return BLOCK_IPC_INVALID;
    }
    block_handle_t *h = &g_handles[dev];
    if (h->binding == OA_BLOCK_BINDING_DIRECT) {
        if (!h->ops || !h->ops->read) {
            return BLOCK_IPC_NO_DEVICE;
        }
        return h->ops->read(h->instance, lba, count, buf);
    }
    unsigned long long capacity = block_capacity(dev);
    if (capacity == 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (lba + count > capacity) {
        return BLOCK_IPC_INVALID;
    }
    block_conn_t *conn = &g_conns[h->conn];
    unsigned int done = 0;
    while (done < count) {
        unsigned int chunk = count - done;
        if (chunk > BLOCK_IPC_MAX_SECTORS) {
            chunk = (unsigned int)BLOCK_IPC_MAX_SECTORS;
        }
        int rc = block_io_retry_read(conn, h->device_id,
                                     (unsigned long)(lba + done), chunk);
        if (rc != 0) {
            return rc;
        }
        memcpy(buf + (unsigned long)done * BLOCK_SECTOR_SIZE, conn->page,
               (unsigned long)chunk * BLOCK_SECTOR_SIZE);
        done += chunk;
    }
    return 0;
}

OA_BLOCK_WEAK int block_write(int dev, unsigned long long lba,
                              unsigned int count, const unsigned char *buf) {
    if (!handle_valid(dev) || !buf || count == 0) {
        return BLOCK_IPC_INVALID;
    }
    block_handle_t *h = &g_handles[dev];
    if (h->binding == OA_BLOCK_BINDING_DIRECT) {
        if (!h->ops || !h->ops->write) {
            return BLOCK_IPC_NO_DEVICE;
        }
        return h->ops->write(h->instance, lba, count, buf);
    }
    unsigned long long capacity = block_capacity(dev);
    if (capacity == 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (lba + count > capacity) {
        return BLOCK_IPC_INVALID;
    }
    block_conn_t *conn = &g_conns[h->conn];
    unsigned int done = 0;
    while (done < count) {
        unsigned int chunk = count - done;
        if (chunk > BLOCK_IPC_MAX_SECTORS) {
            chunk = (unsigned int)BLOCK_IPC_MAX_SECTORS;
        }
        memcpy(conn->page, buf + (unsigned long)done * BLOCK_SECTOR_SIZE,
               (unsigned long)chunk * BLOCK_SECTOR_SIZE);
        int rc = block_io_retry_write(conn, h->device_id,
                                      (unsigned long)(lba + done), chunk);
        if (rc != 0) {
            return rc;
        }
        done += chunk;
    }
    return 0;
}

OA_BLOCK_WEAK int block_flush(int dev) {
    if (!handle_valid(dev)) {
        return BLOCK_IPC_INVALID;
    }
    block_handle_t *h = &g_handles[dev];
    if (h->binding == OA_BLOCK_BINDING_DIRECT) {
        if (!h->ops || !h->ops->flush) {
            return BLOCK_IPC_NO_DEVICE;
        }
        return h->ops->flush(h->instance);
    }
    if (h->conn < 0 || h->conn >= BLOCK_CLIENT_CONNS) {
        return BLOCK_IPC_NO_DEVICE;
    }
    block_conn_t *conn = &g_conns[h->conn];
    int rc = block_wait_service(conn, h->device_id);
    if (rc != 0) {
        return rc;
    }
    return block_io_retry_flush(conn, h->device_id);
}
