/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block device service core.  A service process may host multiple block
 * devices (device_id 0..N-1); the per-app generated glue supplies the driver
 * ops table.  The process main under system/block owns the endpoint and loop.
 */

#include "block_service.h"
#include "block_driver.h"
#include "block_ipc.h"
#include "mk.h"

#define BLOCK_SERVICE_MAX_CLIENTS 4
#define BLOCK_SERVICE_ATTACH_VA(slot) \
    (BLOCK_IPC_SHM_VA + (unsigned long)(slot) * BLOCK_IPC_SHM_SIZE)

typedef struct {
    const oa_block_service_device_t *cfg;
    unsigned long long capacity;
    int initialized;
} block_service_dev_t;

typedef struct {
    int used;
    long pid;
    unsigned char *page;
    long shm_id;
    unsigned int shm_token;
} block_service_client_t;

static block_service_dev_t g_devs[BLOCK_IPC_MAX_DEVICES];
static int g_dev_count;
static block_service_client_t g_clients[BLOCK_SERVICE_MAX_CLIENTS];

__attribute__((weak))
int oa_block_service_device_count(void) {
    return 0;
}

__attribute__((weak))
const oa_block_service_device_t *oa_block_service_device_at(int index) {
    (void)index;
    return 0;
}

static block_service_dev_t *lookup_device(unsigned int device_id) {
    if (device_id >= (unsigned int)g_dev_count) {
        return 0;
    }
    block_service_dev_t *dev = &g_devs[device_id];
    if (!dev->initialized || !dev->cfg || !dev->cfg->ops) {
        return 0;
    }
    return dev;
}

static block_service_client_t *find_client(long pid, int create) {
    block_service_client_t *free_slot = 0;
    for (int i = 0; i < BLOCK_SERVICE_MAX_CLIENTS; i++) {
        if (g_clients[i].used && g_clients[i].pid == pid) {
            return &g_clients[i];
        }
        if (!g_clients[i].used && !free_slot) {
            free_slot = &g_clients[i];
        }
    }
    return create ? free_slot : 0;
}

static block_service_client_t *client_for_msg(const mk_msg_t *msg) {
    if (!msg) {
        return 0;
    }
    block_service_client_t *client = find_client(msg->from, 0);
    if (!client || !client->page) {
        return 0;
    }
    return client;
}

static void op_attach(mk_msg_t *msg) {
    if (msg->words[0] != BLOCK_IPC_MAGIC ||
        msg->words[1] != BLOCK_IPC_VERSION || msg->cap == 0) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    unsigned int device_id = (unsigned int)msg->words[2];
    block_service_dev_t *dev = lookup_device(device_id);
    if (!dev) {
        msg->code = BLOCK_IPC_NO_DEVICE;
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
    block_service_client_t *client = find_client(msg->from, 1);
    if (!client) {
        msg->code = BLOCK_IPC_NO_MEMORY;
        return;
    }
    if (client->page && client->shm_id == (long)object &&
        client->shm_token == msg->cap) {
        client->pid = msg->from;
        client->used = 1;
        msg->words[4] = (unsigned long)dev->capacity;
        msg->code = BLOCK_IPC_OK;
        return;
    }
    unsigned long va = BLOCK_SERVICE_ATTACH_VA(
        (int)(client - g_clients));
    if (client->page) {
        (void)mk_shm_unmap(client->shm_id, va);
    }
    if (client->shm_token != 0 && client->shm_token != msg->cap) {
        (void)mk_cap_revoke_token(client->shm_token);
    }
    client->page = 0;
    client->shm_id = 0;
    client->shm_token = 0;
    if (mk_shm_map(object, va, MK_SHM_READ | MK_SHM_WRITE) != 0) {
        msg->code = BLOCK_IPC_NO_MEMORY;
        return;
    }
    client->used = 1;
    client->pid = msg->from;
    client->shm_id = (long)object;
    client->shm_token = msg->cap;
    client->page = (unsigned char *)va;
    msg->words[4] = (unsigned long)dev->capacity;
    msg->code = BLOCK_IPC_OK;
}

static void op_capacity(mk_msg_t *msg) {
    block_service_client_t *client = client_for_msg(msg);
    if (!client) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned int device_id = (unsigned int)msg->words[0];
    block_service_dev_t *dev = lookup_device(device_id);
    if (!dev) {
        msg->code = BLOCK_IPC_NO_DEVICE;
        return;
    }
    msg->words[1] = (unsigned long)dev->capacity;
    msg->code = BLOCK_IPC_OK;
}

static void op_read(mk_msg_t *msg) {
    block_service_client_t *client = client_for_msg(msg);
    if (!client) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned int device_id = (unsigned int)msg->words[0];
    unsigned long long lba = msg->words[1];
    unsigned long count = msg->words[2];
    block_service_dev_t *dev = lookup_device(device_id);
    if (!dev) {
        msg->code = BLOCK_IPC_NO_DEVICE;
        return;
    }
    if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
        lba + count > dev->capacity) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    msg->code = dev->cfg->ops->read(dev->cfg->instance, lba,
                                    (unsigned int)count, client->page);
}

static void op_write(mk_msg_t *msg) {
    block_service_client_t *client = client_for_msg(msg);
    if (!client) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned int device_id = (unsigned int)msg->words[0];
    unsigned long long lba = msg->words[1];
    unsigned long count = msg->words[2];
    block_service_dev_t *dev = lookup_device(device_id);
    if (!dev) {
        msg->code = BLOCK_IPC_NO_DEVICE;
        return;
    }
    if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
        lba + count > dev->capacity) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    msg->code = dev->cfg->ops->write(dev->cfg->instance, lba,
                                     (unsigned int)count, client->page);
}

static void op_flush(mk_msg_t *msg) {
    block_service_client_t *client = client_for_msg(msg);
    if (!client) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned int device_id = (unsigned int)msg->words[0];
    block_service_dev_t *dev = lookup_device(device_id);
    if (!dev) {
        msg->code = BLOCK_IPC_NO_DEVICE;
        return;
    }
    msg->code = dev->cfg->ops->flush
                    ? dev->cfg->ops->flush(dev->cfg->instance)
                    : 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(mk_msg_t *msg);
} block_ipc_op_t;

#include "block_ipc_dispatch.generated.h"

int block_service_init(void) {
    int count = oa_block_service_device_count();
    if (count <= 0 || count > BLOCK_IPC_MAX_DEVICES) {
        return -2;
    }
    for (int i = 0; i < count; i++) {
        const oa_block_service_device_t *cfg = oa_block_service_device_at(i);
        if (!cfg || !cfg->ops || !cfg->ops->init) {
            return -2;
        }
        if (cfg->ops->init(cfg->instance) != 0) {
            return -2;
        }
        g_devs[i].cfg = cfg;
        g_devs[i].capacity = cfg->ops->capacity
                                 ? cfg->ops->capacity(cfg->instance)
                                 : 0;
        g_devs[i].initialized = 1;
    }
    g_dev_count = count;
    return 0;
}

int block_service_device_count(void) {
    return g_dev_count;
}

unsigned long long block_service_capacity(int device_id) {
    block_service_dev_t *dev = lookup_device((unsigned int)device_id);
    return dev ? dev->capacity : 0;
}

const char *block_service_device_name(int device_id) {
    block_service_dev_t *dev = lookup_device((unsigned int)device_id);
    return dev ? dev->cfg->name : 0;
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
