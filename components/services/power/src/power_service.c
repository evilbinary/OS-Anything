/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 power service core.  Clients attach a per-client 4 KiB SHM page that
 * carries power_status_t snapshots.  Opcode dispatch is generated from
 * power.ipc.
 */

#include "power_service.h"
#include "power.h"
#include "power_ipc.h"
#include "ipc_service_util.h"
#include "runtime.h"

#include <string.h>

#define POWER_SERVICE_MAX_CLIENTS 8

typedef struct {
    int used;
    long pid;
    long shm_id;
    unsigned int shm_token;
    unsigned char *page;
    unsigned long va;
} power_session_t;

static power_session_t g_sessions[POWER_SERVICE_MAX_CLIENTS];

static power_session_t *session_find(long pid) {
    for (int i = 0; i < POWER_SERVICE_MAX_CLIENTS; i++) {
        if (g_sessions[i].used && g_sessions[i].pid == pid) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static void reap_dead_sessions(void) {
    for (int i = 0; i < POWER_SERVICE_MAX_CLIENTS; i++) {
        power_session_t *session = &g_sessions[i];
        if (!session->used || ipc_service_task_alive(session->pid)) {
            continue;
        }
        if (session->shm_id > 0 && session->va != 0) {
            (void)rt_shm_unmap(session->shm_id, session->va);
        }
        memset(session, 0, sizeof(*session));
    }
}

static power_session_t *session_alloc(long pid) {
    power_session_t *existing = session_find(pid);
    if (existing) {
        return existing;
    }
    reap_dead_sessions();
    for (int i = 0; i < POWER_SERVICE_MAX_CLIENTS; i++) {
        if (!g_sessions[i].used) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static int session_slot(power_session_t *session) {
    return (int)(session - g_sessions);
}

static void op_attach(oa_ipc_msg_t *msg) {
    if (msg->words[0] != POWER_IPC_MAGIC ||
        msg->words[1] != POWER_IPC_VERSION || msg->cap == 0) {
        msg->code = POWER_IPC_INVALID;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (rt_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != OA_CAP_OBJ_SHM) {
        msg->code = POWER_IPC_INVALID;
        return;
    }
    reap_dead_sessions();
    power_session_t *session = session_alloc(msg->from);
    if (!session) {
        msg->code = POWER_IPC_NO_MEMORY;
        return;
    }
    int slot = session_slot(session);
    long old_shm_id = session->shm_id;
    unsigned int old_shm_token = session->shm_token;
    unsigned long old_va = session->va;
    memset(session, 0, sizeof(*session));
    if (old_shm_id > 0 && old_va != 0) {
        (void)rt_shm_unmap(old_shm_id, old_va);
    }
    if (old_shm_token != 0 && old_shm_token != msg->cap) {
        (void)rt_cap_revoke_token(old_shm_token);
    }
    unsigned long va =
        POWER_IPC_SHM_VA + (unsigned long)slot * POWER_IPC_SHM_SIZE;
    if (rt_shm_map((long)object, va, OA_SHM_READ | OA_SHM_WRITE) != 0) {
        msg->code = POWER_IPC_NO_MEMORY;
        return;
    }
    session->used = 1;
    session->pid = msg->from;
    session->shm_id = (long)object;
    session->shm_token = msg->cap;
    session->page = (unsigned char *)va;
    session->va = va;
    msg->code = 0;
    msg->words[0] = 0;
}

static power_session_t *require_session(oa_ipc_msg_t *msg) {
    power_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = POWER_IPC_NO_CLIENT;
        return 0;
    }
    return session;
}

static void op_init(oa_ipc_msg_t *msg) {
    if (!require_session(msg)) {
        return;
    }
    ipc_service_reply_rc(msg, power_init());
}

static void op_poll(oa_ipc_msg_t *msg) {
    if (!require_session(msg)) {
        return;
    }
    ipc_service_reply_rc(msg, power_poll());
}

static void op_get_status(oa_ipc_msg_t *msg) {
    power_session_t *session = require_session(msg);
    if (!session) {
        return;
    }
    power_status_t st;
    int rc = power_get_status(&st);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    if (sizeof(st) > POWER_IPC_STATUS_MAX) {
        msg->code = POWER_IPC_INVALID;
        return;
    }
    memcpy(session->page + POWER_IPC_STATUS_OFFSET, &st, sizeof(st));
    msg->code = 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} power_ipc_op_t;

#include "power_ipc_dispatch.generated.h"

int power_service_init(void) {
    memset(g_sessions, 0, sizeof(g_sessions));
    return power_init();
}

int power_service_poll(void) {
    return power_poll();
}

int power_service_handle(void *raw) {
    if (!raw) {
        return POWER_IPC_INVALID;
    }
    oa_ipc_msg_t *msg = (oa_ipc_msg_t *)raw;
    msg->code = 0;
    for (unsigned int i = 0; i < POWER_IPC_DISPATCH_COUNT; i++) {
        if (g_power_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_power_ipc_dispatch[i].fn(msg);
            return (int)msg->code;
        }
    }
    msg->code = POWER_IPC_INVALID;
    return (int)msg->code;
}
