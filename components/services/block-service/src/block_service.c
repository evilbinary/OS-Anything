/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service core.  The process main under system/block owns the
 * endpoint and loop; this component owns device init, attach state and the
 * request/response protocol.
 */

#include "block_service.h"
#include "block.h"
#include "block_ipc.h"
#include "mk.h"

static unsigned char *g_page;
static long g_shm_id;
static unsigned int g_shm_token;
static unsigned long g_capacity;

static int block_service_attach(mk_msg_t *msg) {
    if (msg->words[4] != BLOCK_IPC_MAGIC ||
        msg->words[5] != BLOCK_IPC_VERSION || msg->cap == 0) {
        return BLOCK_IPC_INVALID;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (mk_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != MK_CAP_OBJ_SHM) {
        return BLOCK_IPC_INVALID;
    }

    long old_shm_id = g_shm_id;
    unsigned int old_shm_token = g_shm_token;
    g_shm_id = 0;
    g_shm_token = 0;
    g_page = 0;
    if (old_shm_id > 0) {
        (void)mk_shm_unmap(old_shm_id, BLOCK_IPC_SHM_VA);
    }
    /* The old cap may already have been freed when its owner exited and the
     * kernel reused the same CNode slot for this new cap.  Never revoke the
     * cap we are about to install. */
    if (old_shm_token != 0 && old_shm_token != msg->cap) {
        (void)mk_cap_revoke_token(old_shm_token);
    }
    g_shm_token = msg->cap;
    if (mk_shm_map(object, BLOCK_IPC_SHM_VA,
                   MK_SHM_READ | MK_SHM_WRITE) != 0) {
        return BLOCK_IPC_NO_MEMORY;
    }
    g_shm_id = (long)object;
    g_page = (unsigned char *)BLOCK_IPC_SHM_VA;
    msg->words[4] = (unsigned long)g_capacity;
    return BLOCK_IPC_OK;
}

static int block_service_request(mk_msg_t *msg) {
    if (msg->label != BLOCK_IPC_LABEL) {
        return BLOCK_IPC_INVALID;
    }
    switch (msg->words[0]) {
    case BLOCK_OP_ATTACH:
        return block_service_attach(msg);
    case BLOCK_OP_CAPACITY:
        if (!g_page) {
            return BLOCK_IPC_NO_CLIENT;
        }
        msg->words[1] = (unsigned long)g_capacity;
        return BLOCK_IPC_OK;
    case BLOCK_OP_READ:
    case BLOCK_OP_WRITE: {
        if (!g_page) {
            return BLOCK_IPC_NO_CLIENT;
        }
        unsigned long long lba = msg->words[1];
        unsigned long count = msg->words[2];
        if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
            lba + count > g_capacity) {
            return BLOCK_IPC_INVALID;
        }
        if (msg->words[0] == BLOCK_OP_READ) {
            return block_read(lba, (unsigned int)count, g_page);
        }
        return block_write(lba, (unsigned int)count, g_page);
    }
    case BLOCK_OP_FLUSH:
        return block_flush();
    default:
        return BLOCK_IPC_INVALID;
    }
}

int block_service_init(void) {
    if (block_init() != 0) {
        return -2;
    }
    g_capacity = (unsigned long)block_capacity();
    return 0;
}

unsigned long long block_service_capacity(void) {
    return (unsigned long long)g_capacity;
}

int block_service_handle(void *msg) {
    if (!msg) {
        return BLOCK_IPC_INVALID;
    }
    return block_service_request((mk_msg_t *)msg);
}
