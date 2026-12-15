/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service core.  The process main under system/block owns the
 * endpoint and loop; this component owns device init, attach state and the
 * request/response protocol.  Opcode dispatch is generated from block.ipc.
 */

#include "block_service.h"
#include "block.h"
#include "block_ipc.h"
#include "mk.h"

static unsigned char *g_page;
static long g_shm_id;
static unsigned int g_shm_token;
static unsigned long long g_capacity;
static int g_dev;

static void op_attach(mk_msg_t *msg) {
    if (msg->words[0] != BLOCK_IPC_MAGIC ||
        msg->words[1] != BLOCK_IPC_VERSION || msg->cap == 0) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (mk_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != MK_CAP_OBJ_SHM) {
        msg->code = BLOCK_IPC_INVALID;
        return;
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
        msg->code = BLOCK_IPC_NO_MEMORY;
        return;
    }
    g_shm_id = (long)object;
    g_page = (unsigned char *)BLOCK_IPC_SHM_VA;
    msg->words[4] = (unsigned long)g_capacity;
    msg->code = BLOCK_IPC_OK;
}

static void op_capacity(mk_msg_t *msg) {
    if (!g_page) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    msg->words[1] = (unsigned long)g_capacity;
    msg->code = BLOCK_IPC_OK;
}

static void op_read(mk_msg_t *msg) {
    if (!g_page) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned long long lba = msg->words[0];
    unsigned long count = msg->words[1];
    if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
        lba + count > g_capacity) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    msg->code = block_read(g_dev, lba, (unsigned int)count, g_page);
}

static void op_write(mk_msg_t *msg) {
    if (!g_page) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned long long lba = msg->words[0];
    unsigned long count = msg->words[1];
    if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
        lba + count > g_capacity) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    msg->code = block_write(g_dev, lba, (unsigned int)count, g_page);
}

static void op_flush(mk_msg_t *msg) {
    msg->code = block_flush(g_dev);
}

typedef struct {
    unsigned int op;
    void (*fn)(mk_msg_t *msg);
} block_ipc_op_t;

#include "block_ipc_dispatch.generated.h"

int block_service_init(void) {
    g_dev = block_open(0);
    if (g_dev < 0) {
        return -2;
    }
    g_capacity = block_capacity(g_dev);
    return 0;
}

unsigned long long block_service_capacity(void) {
    return g_capacity;
}

int block_service_handle(void *raw) {
    if (!raw) {
        return BLOCK_IPC_INVALID;
    }
    mk_msg_t *msg = (mk_msg_t *)raw;
    msg->code = 0;
    for (unsigned int i = 0; i < BLOCK_IPC_DISPATCH_COUNT; i++) {
        if (g_block_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_block_ipc_dispatch[i].fn(msg);
            return (int)msg->code;
        }
    }
    msg->code = BLOCK_IPC_INVALID;
    return (int)msg->code;
}
