/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * User-space block.v1 client.  It implements the same function-call ABI as
 * the in-process virtio-blk driver, but forwards each request to the EL0
 * block service over MK_EP_BLOCK.  The filesystem code is unchanged.
 */

#include "block.h"
#include "block_ipc.h"
#include "mk.h"

#define BLOCK_SECTOR_SIZE 512UL

static unsigned char *g_page;
static long g_shm_id;
static unsigned long g_capacity;
static unsigned int g_shm_token;
static int g_ep;
static int g_ready;
static int g_attached;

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

    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = BLOCK_IPC_LABEL;
    msg.words[0] = BLOCK_OP_ATTACH;
    msg.words[4] = BLOCK_IPC_MAGIC;
    msg.words[5] = BLOCK_IPC_VERSION;
    msg.cap = g_shm_token;
    long call = mk_ipc_call(g_ep, &msg);
    if (call < 0) {
        return (int)call;
    }
    if (msg.code != BLOCK_IPC_OK) {
        return (int)msg.code;
    }
    g_capacity = msg.words[4];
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
    if (rc != 0) {
    }
    return rc;
}

static int block_request(unsigned long op, unsigned long long lba,
                         unsigned long count, int retried) {
    if (!g_attached) {
        int rc = block_wait_service();
        if (rc != 0) {
            return rc;
        }
    }

    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = BLOCK_IPC_LABEL;
    msg.words[0] = op;
    msg.words[1] = (unsigned long)lba;
    msg.words[2] = count;
    long rc = mk_ipc_call(g_ep, &msg);
    if (rc < 0) {
        g_attached = 0;
        if (!retried) {
            int arc = block_wait_service();
            if (arc == 0) {
                return block_request(op, lba, count, 1);
            }
        }
        return (int)rc;
    }
    if (msg.code == BLOCK_IPC_NO_CLIENT && !retried) {
        g_attached = 0;
        int arc = block_wait_service();
        if (arc == 0) {
            return block_request(op, lba, count, 1);
        }
    }
    if (msg.code != BLOCK_IPC_OK) {
        g_attached = 0;
    }
    return (int)msg.code;
}

int block_init(void) {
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

unsigned long long block_capacity(void) {
    if (!g_ready && block_init() != 0) {
        return 0;
    }
    return g_capacity;
}

int block_read(unsigned long long lba, unsigned int count,
               unsigned char *buf) {
    if (!buf || count == 0) {
        return BLOCK_IPC_INVALID;
    }
    if (!g_ready && block_init() != 0) {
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
        int rc = block_request(BLOCK_OP_READ, lba + done, chunk, 0);
        if (rc != 0) {
            return rc;
        }
        memcpy(buf + (unsigned long)done * BLOCK_SECTOR_SIZE, g_page,
               (unsigned long)chunk * BLOCK_SECTOR_SIZE);
        done += chunk;
    }
    return 0;
}

int block_write(unsigned long long lba, unsigned int count,
                const unsigned char *buf) {
    if (!buf || count == 0) {
        return BLOCK_IPC_INVALID;
    }
    if (!g_ready && block_init() != 0) {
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
        int rc = block_request(BLOCK_OP_WRITE, lba + done, chunk, 0);
        if (rc != 0) {
            return rc;
        }
        done += chunk;
    }
    return 0;
}

int block_flush(void) {
    if (!g_ready && block_init() != 0) {
        return BLOCK_IPC_NO_DEVICE;
    }
    return block_request(BLOCK_OP_FLUSH, 0, 0, 0);
}
