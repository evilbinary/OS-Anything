/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * User-space block.v1 client.  Message encoding and IPC stubs are generated
 * from system/shared/bindings/block.ipc.yml; this file keeps the stateful
 * SHM/attach/reconnect transport and the public block.v1 wrappers.
 *
 * These symbols are weak because libuser is linked into every EL0 app:
 * profiles that link virtio-blk directly (and the block service process
 * itself) provide strong block_* definitions that override this client.
 */

#include "block.h"
#include "block_ipc.h"
#include "mk.h"

#define BLOCK_SECTOR_SIZE 512UL
#define OA_BLOCK_WEAK __attribute__((weak))

static unsigned char *g_page;
static long g_shm_id;
static unsigned long g_capacity;
static unsigned int g_shm_token;
static int g_ep;
static int g_ready;
static int g_attached;

#define BLOCK_CLIENT_HANDLES 4

static int g_handle_used[BLOCK_CLIENT_HANDLES];

static int handle_valid(int dev) {
    return dev >= 0 && dev < BLOCK_CLIENT_HANDLES && g_handle_used[dev];
}

static int block_bind_endpoint(void) {
    long token = mk_cap_token(MK_CAP_OBJ_ENDPOINT, MK_EP_BLOCK);
    if (token > 0) {
        mk_ipc_bind_cap(MK_EP_BLOCK, (unsigned int)token);
        g_ep = MK_EP_BLOCK;
        return 0;
    }

    /* The kernel grants a direct boot cap; after a block service restart the
     * old cap is revoked, so fall back to the service registry. */
    service_cap_handle_t handle;
    int rc = oa_service_cap_request("block", 1, 0, &handle);
    if (rc < 0) {
        return rc;
    }
    if (handle.binding != SERVICE_BINDING_IPC || handle.endpoint <= 0 ||
        handle.cap == 0) {
        return -95;
    }
    g_ep = handle.endpoint;
    return 0;
}

static long block_call(mk_msg_t *msg) {
    if (g_ep <= 0) {
        int rc = block_bind_endpoint();
        if (rc != 0) {
            return rc;
        }
    }
    return mk_ipc_call(g_ep, msg);
}

/* Generated from block.ipc: block_ipc_attach/read/write/flush/capacity. */
#include "block_ipc_client.generated.h"

static int block_attach(void) {
    if (g_attached) {
        return 0;
    }
    int rc = block_bind_endpoint();
    if (rc != 0) {
        return rc;
    }
    if (g_shm_id <= 0) {
        g_shm_id = mk_shm_create(BLOCK_IPC_SHM_SIZE,
                                 MK_SHM_READ | MK_SHM_WRITE);
        if (g_shm_id <= 0) {
            return BLOCK_IPC_NO_MEMORY;
        }
        if (mk_shm_map(g_shm_id, BLOCK_IPC_SHM_VA,
                       MK_SHM_READ | MK_SHM_WRITE) != 0) {
            return BLOCK_IPC_NO_MEMORY;
        }
        g_page = (unsigned char *)BLOCK_IPC_SHM_VA;
    }
    if (g_shm_token == 0) {
        long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)g_shm_id);
        if (token <= 0) {
            return BLOCK_IPC_NO_DEVICE;
        }
        g_shm_token = (unsigned int)token;
    }
    long capacity = block_ipc_attach(BLOCK_IPC_MAGIC, BLOCK_IPC_VERSION,
                                     g_shm_token);
    if (capacity <= 0) {
        return capacity < 0 ? (int)capacity : BLOCK_IPC_INVALID;
    }
    g_capacity = (unsigned long)capacity;
    g_attached = 1;
    return 0;
}

static int block_wait_service(void) {
    int rc = BLOCK_IPC_NO_DEVICE;
    for (int i = 0; i < 100; i++) {
        rc = block_attach();
        if (rc == 0) {
            return 0;
        }
        if (rc != BLOCK_IPC_NO_DEVICE && rc != MK_EPIPE &&
            rc != MK_EAGAIN && rc != BLOCK_IPC_NO_CLIENT) {
            break;
        }
        mk_sleep(10);
    }
    return rc;
}

static int block_io_retry_read(unsigned long lba, unsigned int count) {
    long rc = block_ipc_read(lba, count);
    if (rc != 0) {
        g_attached = 0;
        int arc = block_wait_service();
        if (arc == 0) {
            rc = block_ipc_read(lba, count);
        }
        if (rc != 0) {
            return (int)rc;
        }
    }
    return 0;
}

static int block_io_retry_write(unsigned long lba, unsigned int count) {
    long rc = block_ipc_write(lba, count);
    if (rc != 0) {
        g_attached = 0;
        int arc = block_wait_service();
        if (arc == 0) {
            rc = block_ipc_write(lba, count);
        }
        if (rc != 0) {
            return (int)rc;
        }
    }
    return 0;
}

static int block_client_init(void) {
    if (g_ready) {
        return 0;
    }
    int rc = block_wait_service();
    if (rc != 0) {
        return rc;
    }
    g_ready = 1;
    return 0;
}

OA_BLOCK_WEAK int block_open(const char *name) {
    (void)name;
    for (int i = 0; i < BLOCK_CLIENT_HANDLES; i++) {
        if (!g_handle_used[i]) {
            g_handle_used[i] = 1;
            return i;
        }
    }
    return -12;
}

OA_BLOCK_WEAK int block_close(int dev) {
    if (!handle_valid(dev)) {
        return -22;
    }
    g_handle_used[dev] = 0;
    return 0;
}

OA_BLOCK_WEAK unsigned long long block_capacity(int dev) {
    if (!handle_valid(dev)) {
        return 0;
    }
    if (!g_ready && block_client_init() != 0) {
        return 0;
    }
    return g_capacity;
}

OA_BLOCK_WEAK int block_read(int dev, unsigned long long lba,
                             unsigned int count, unsigned char *buf) {
    if (!handle_valid(dev) || !buf || count == 0) {
        return BLOCK_IPC_INVALID;
    }
    if (!g_ready && block_client_init() != 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (g_capacity != 0 && lba + count > g_capacity) {
        return BLOCK_IPC_INVALID;
    }
    unsigned int done = 0;
    while (done < count) {
        unsigned int chunk = count - done;
        if (chunk > BLOCK_IPC_MAX_SECTORS) {
            chunk = (unsigned int)BLOCK_IPC_MAX_SECTORS;
        }
        int rc = block_io_retry_read((unsigned long)(lba + done), chunk);
        if (rc != 0) {
            return rc;
        }
        memcpy(buf + (unsigned long)done * BLOCK_SECTOR_SIZE, g_page,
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
    if (!g_ready && block_client_init() != 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    if (g_capacity != 0 && lba + count > g_capacity) {
        return BLOCK_IPC_INVALID;
    }
    unsigned int done = 0;
    while (done < count) {
        unsigned int chunk = count - done;
        if (chunk > BLOCK_IPC_MAX_SECTORS) {
            chunk = (unsigned int)BLOCK_IPC_MAX_SECTORS;
        }
        memcpy(g_page, buf + (unsigned long)done * BLOCK_SECTOR_SIZE,
               (unsigned long)chunk * BLOCK_SECTOR_SIZE);
        int rc = block_io_retry_write((unsigned long)(lba + done), chunk);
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
    if (!g_ready && block_client_init() != 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    long rc = block_ipc_flush();
    if (rc != 0) {
        g_attached = 0;
        int arc = block_wait_service();
        if (arc == 0) {
            rc = block_ipc_flush();
        }
        if (rc != 0) {
            return (int)rc;
        }
    }
    return 0;
}
