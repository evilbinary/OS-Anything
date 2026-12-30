/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * EL0 block service core.  Each process hosts a generated list of local
 * devices indexed by service device_id.  Clients attach their own 4 KiB SHM
 * page per service process; the service keeps one session per client pid and
 * dispatches requests by device_id.  Opcode dispatch is generated from
 * block.ipc.
 */

#include "block_service.h"
#include "block.h"
#include "block_ipc.h"
#include "runtime.h"
#include "oa_block_app.generated.h"

#include <string.h>

#define BLOCK_SERVICE_MAX_DEVICES 4
#define BLOCK_SERVICE_MAX_CLIENTS 8

typedef struct {
    int used;
    long pid;
    long shm_id;
    unsigned int shm_token;
    unsigned char *page;
    unsigned long va;
} block_session_t;

static int g_devs[BLOCK_SERVICE_MAX_DEVICES];
static unsigned long long g_caps[BLOCK_SERVICE_MAX_DEVICES];
static int g_device_count;
static block_session_t g_sessions[BLOCK_SERVICE_MAX_CLIENTS];

static int device_valid(int device_id) {
    return device_id >= 0 && device_id < g_device_count;
}

static unsigned long long refresh_capacity(int device_id) {
    if (!device_valid(device_id)) {
        return 0;
    }
    unsigned long long cap = block_capacity(g_devs[device_id]);
    if (cap > 0) {
        g_caps[device_id] = cap;
    }
    return g_caps[device_id];
}

static block_session_t *session_find(long pid) {
    for (int i = 0; i < BLOCK_SERVICE_MAX_CLIENTS; i++) {
        if (g_sessions[i].used && g_sessions[i].pid == pid) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static int task_line_field(const char *line, long len, int index,
                           char *out, unsigned long max) {
    long p = 0;
    for (int i = 0; i < index; i++) {
        while (p < len && line[p] == ' ') {
            p++;
        }
        while (p < len && line[p] != ' ') {
            p++;
        }
    }
    while (p < len && line[p] == ' ') {
        p++;
    }
    long start = p;
    while (p < len && line[p] != ' ') {
        p++;
    }
    long n = p - start;
    if (n <= 0 || max == 0) {
        return -1;
    }
    unsigned long w = 0;
    while (w < (unsigned long)n && w + 1 < max) {
        out[w] = line[start + w];
        w++;
    }
    out[w] = 0;
    return 0;
}

static int task_alive(long pid) {
    char buf[2048];
    long n = rt_task_info(buf, sizeof(buf));
    if (n <= 0) {
        return 0;
    }
    if (n > (long)sizeof(buf)) {
        n = (long)sizeof(buf);
    }
    for (long i = 0; i < n;) {
        long start = i;
        while (i < n && buf[i] != '\n') {
            i++;
        }
        long end = i;
        if (i < n) {
            i++;
        }
        if (end <= start || buf[start] < '0' || buf[start] > '9') {
            continue;
        }
        long p = start;
        long value = 0;
        while (p < end && buf[p] >= '0' && buf[p] <= '9') {
            value = value * 10 + (buf[p] - '0');
            p++;
        }
        if (value != pid) {
            continue;
        }
        char state[12];
        if (task_line_field(buf + start, end - start, 3, state,
                            sizeof(state)) != 0) {
            return 0;
        }
        return !(state[0] == 'd' && state[1] == 'e' && state[2] == 'a' &&
                 state[3] == 'd' && state[4] == 0);
    }
    return 0;
}

static void reap_dead_sessions(void) {
    for (int i = 0; i < BLOCK_SERVICE_MAX_CLIENTS; i++) {
        block_session_t *session = &g_sessions[i];
        if (!session->used || task_alive(session->pid)) {
            continue;
        }
        if (session->shm_id > 0 && session->va != 0) {
            (void)rt_shm_unmap(session->shm_id, session->va);
        }
        /* The client's transferred cap was already cascaded away by
         * cap_release(client); its old slot may now back a new cap. */
        memset(session, 0, sizeof(*session));
    }
}

static block_session_t *session_alloc(long pid) {
    block_session_t *existing = session_find(pid);
    if (existing) {
        return existing;
    }
    for (int i = 0; i < BLOCK_SERVICE_MAX_CLIENTS; i++) {
        if (!g_sessions[i].used) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static void op_attach(oa_ipc_msg_t *msg) {
    reap_dead_sessions();
    int device_id = (int)msg->words[2];
    if (msg->words[0] != BLOCK_IPC_MAGIC ||
        msg->words[1] != BLOCK_IPC_VERSION || msg->cap == 0 ||
        !device_valid(device_id)) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (rt_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != OA_CAP_OBJ_SHM) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }

    block_session_t *session = session_alloc(msg->from);
    if (!session) {
        msg->code = BLOCK_IPC_NO_MEMORY;
        return;
    }
    long old_shm_id = session->shm_id;
    unsigned int old_shm_token = session->shm_token;
    unsigned long old_va = session->va;
    session->used = 0;
    session->pid = 0;
    session->shm_id = 0;
    session->shm_token = 0;
    session->page = 0;
    session->va = 0;
    if (old_shm_id > 0 && old_va != 0) {
        (void)rt_shm_unmap(old_shm_id, old_va);
    }
    /* The old cap may already have been freed when its owner exited and the
     * kernel reused the same CNode slot for this new cap.  Never revoke the
     * cap we are about to install. */
    if (old_shm_token != 0 && old_shm_token != msg->cap) {
        (void)rt_cap_revoke_token(old_shm_token);
    }

    long mapped = rt_shm_map(object, 0, OA_SHM_READ | OA_SHM_WRITE);
    if (mapped <= 0) {
        msg->code = BLOCK_IPC_NO_MEMORY;
        return;
    }
    unsigned long va = (unsigned long)mapped;
    session->used = 1;
    session->pid = msg->from;
    session->shm_id = (long)object;
    session->shm_token = msg->cap;
    session->page = (unsigned char *)(unsigned long)va;
    session->va = va;
    msg->words[4] = (unsigned long)refresh_capacity(device_id);
    msg->code = BLOCK_IPC_OK;
}

static void op_capacity(oa_ipc_msg_t *msg) {
    int device_id = (int)msg->words[0];
    if (!device_valid(device_id) || !session_find(msg->from)) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    msg->words[1] = (unsigned long)refresh_capacity(device_id);
    msg->code = BLOCK_IPC_OK;
}

static void op_read(oa_ipc_msg_t *msg) {
    int device_id = (int)msg->words[2];
    block_session_t *session = session_find(msg->from);
    if (!device_valid(device_id) || !session || !session->page) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned long long lba = msg->words[0];
    unsigned long count = msg->words[1];
    unsigned long long cap = refresh_capacity(device_id);
    if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
        lba + count > cap) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    msg->code = block_read(g_devs[device_id], lba, (unsigned int)count,
                           session->page);
}

static void op_write(oa_ipc_msg_t *msg) {
    int device_id = (int)msg->words[2];
    block_session_t *session = session_find(msg->from);
    if (!device_valid(device_id) || !session || !session->page) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    unsigned long long lba = msg->words[0];
    unsigned long count = msg->words[1];
    unsigned long long cap = refresh_capacity(device_id);
    if (count == 0 || count > BLOCK_IPC_MAX_SECTORS ||
        lba + count > cap) {
        msg->code = BLOCK_IPC_INVALID;
        return;
    }
    msg->code = block_write(g_devs[device_id], lba, (unsigned int)count,
                            session->page);
}

static void op_flush(oa_ipc_msg_t *msg) {
    int device_id = (int)msg->words[0];
    if (!device_valid(device_id) || !session_find(msg->from)) {
        msg->code = BLOCK_IPC_NO_CLIENT;
        return;
    }
    msg->code = block_flush(g_devs[device_id]);
}

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} block_ipc_op_t;

#include "block_ipc_dispatch.generated.h"

int block_service_init(void) {
    const oa_block_app_config_t *cfg = &g_oa_block_app_config;
    g_device_count = 0;
    for (int i = 0; i < BLOCK_SERVICE_MAX_CLIENTS; i++) {
        g_sessions[i].used = 0;
        g_sessions[i].pid = 0;
        g_sessions[i].shm_id = 0;
        g_sessions[i].shm_token = 0;
        g_sessions[i].page = 0;
        g_sessions[i].va = 0;
    }
    if (cfg->service_device_count >
        (unsigned long)BLOCK_SERVICE_MAX_DEVICES) {
        return -12;
    }
    if (cfg->service_device_count > 0) {
        for (unsigned long i = 0; i < cfg->service_device_count; i++) {
            const char *name = cfg->service_devices[i];
            int dev = block_open(name);
            if (dev < 0) {
                return -2;
            }
            g_devs[i] = dev;
            g_caps[i] = block_capacity(dev);
        }
        g_device_count = (int)cfg->service_device_count;
    } else {
        int dev = block_open(0);
        if (dev < 0) {
            return -2;
        }
        g_devs[0] = dev;
        g_caps[0] = block_capacity(dev);
        g_device_count = 1;
    }
    return 0;
}

int block_service_device_count(void) {
    return g_device_count;
}

unsigned long long block_service_capacity_at(int device_id) {
    return refresh_capacity(device_id);
}

unsigned long long block_service_capacity(void) {
    return block_service_capacity_at(0);
}

int block_service_handle(void *raw) {
    if (!raw) {
        return BLOCK_IPC_INVALID;
    }
    oa_ipc_msg_t *msg = (oa_ipc_msg_t *)raw;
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
