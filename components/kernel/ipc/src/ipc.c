/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Synchronous endpoint IPC.  This component owns the endpoint table, message
 * copies, endpoint capabilities and blocking/wakeup decisions.  It is
 * replaceable through ipc.v1; the privileged kernel only dispatches syscalls.
 */

#include "ipc.h"
#include "aspace.h"
#include "cap.h"
#include "process.h"
#include "string.h"
#include "syscall.h"
#include "usercopy.h"

typedef struct {
    int used;
    int owner;
    int has_msg;
    int sender;
    unsigned long sender_va;
    oa_ipc_msg_t msg;
    int recv_wait;
    unsigned long recv_va;
    int reply_pending;
    int reply_to;
    unsigned long reply_va;
    int oneway;
} ipc_endpoint_t;

static ipc_endpoint_t g_endpoints[OA_IPC_MAX_ENDPOINTS];
static void (*g_idle_hook)(void);
static void (*g_wake_hook)(int pid);
static int (*g_pick_hook)(int current);

void ipc_set_idle_hook(void (*fn)(void)) {
    g_idle_hook = fn;
}

void ipc_set_wake_hook(void (*fn)(int pid)) {
    g_wake_hook = fn;
}

void ipc_set_pick_hook(int (*fn)(int current)) {
    g_pick_hook = fn;
}

static void wake_task(int pid) {
    process_wake(pid);
    if (g_wake_hook) {
        g_wake_hook(pid);
    }
}

int ipc_init(void) {
    for (int i = 0; i < OA_IPC_MAX_ENDPOINTS; i++) {
        g_endpoints[i].used = 0;
        g_endpoints[i].owner = 0;
        g_endpoints[i].has_msg = 0;
        g_endpoints[i].recv_wait = 0;
        g_endpoints[i].reply_pending = 0;
        g_endpoints[i].oneway = 0;
    }
    return 0;
}

int ipc_create(unsigned int ep, int owner) {
    if (ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS || owner <= 0) {
        return OA_IPC_EINVAL;
    }
    g_endpoints[ep].used = 1;
    g_endpoints[ep].owner = owner;
    g_endpoints[ep].has_msg = 0;
    g_endpoints[ep].oneway = 0;
    return 0;
}

int ipc_grant(int pid, unsigned int ep) {
    if (pid <= 0 || ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS ||
        !g_endpoints[ep].used) {
        return OA_IPC_EINVAL;
    }
    int token = cap_grant_base(pid, OA_CAP_OBJ_ENDPOINT, ep, 0xFFFFFFFFu);
    return token < 0 ? token : 0;
}

int ipc_grant_rights(int pid, unsigned int ep, unsigned int rights) {
    if (pid <= 0 || ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS ||
        !g_endpoints[ep].used || rights == 0) {
        return OA_IPC_EINVAL;
    }
    return cap_grant(pid, OA_CAP_OBJ_ENDPOINT, ep, rights, 0);
}

int ipc_derive_rights(int pid, unsigned int parent, unsigned int rights) {
    if (pid <= 0 || parent == 0 || rights == 0) {
        return OA_IPC_EINVAL;
    }
    return cap_derive(pid, parent, rights);
}

int ipc_revoke_token(int pid, unsigned int token) {
    if (pid <= 0 || token == 0) {
        return OA_IPC_EINVAL;
    }
    return cap_revoke_token(pid, token);
}

int ipc_revoke(int pid, unsigned int ep) {
    if (pid <= 0 || ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return OA_IPC_EINVAL;
    }
    return cap_revoke(pid, OA_CAP_OBJ_ENDPOINT, ep);
}

int ipc_revoke_endpoint(unsigned int ep) {
    if (ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return OA_IPC_EINVAL;
    }
    return cap_revoke_object(OA_CAP_OBJ_ENDPOINT, ep);
}

int ipc_endpoint_owner(unsigned int ep) {
    if (ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS || !g_endpoints[ep].used) {
        return -1;
    }
    return g_endpoints[ep].owner;
}

static void fail_waiter(int pid, int code) {
    if (pid <= 0) {
        return;
    }
    unsigned long *frame = (unsigned long *)process_frame(pid);
    if (frame) {
        frame[0] = (unsigned long)code;
    }
    if (process_is_blocked(pid)) {
        process_wake(pid);
        if (g_wake_hook) {
            g_wake_hook(pid);
        }
    }
}

int ipc_release(int pid) {
    for (int ep = 1; ep < OA_IPC_MAX_ENDPOINTS; ep++) {
        ipc_endpoint_t *endpoint = &g_endpoints[ep];
        if (endpoint->sender == pid) {
            endpoint->has_msg = 0;
            endpoint->sender = 0;
            endpoint->sender_va = 0;
        }
        if (endpoint->reply_to == pid) {
            endpoint->reply_pending = 0;
            endpoint->reply_to = 0;
            endpoint->reply_va = 0;
        }
        if (endpoint->recv_wait == pid) {
            endpoint->recv_wait = 0;
            endpoint->recv_va = 0;
        }
        if (!endpoint->used || endpoint->owner != pid) {
            continue;
        }
        if (endpoint->has_msg && endpoint->sender > 0) {
            fail_waiter(endpoint->sender, OA_IPC_EPIPE);
        }
        if (endpoint->reply_pending && endpoint->reply_to > 0) {
            fail_waiter(endpoint->reply_to, OA_IPC_EPIPE);
        }
        endpoint->used = 0;
        endpoint->owner = 0;
        endpoint->has_msg = 0;
        endpoint->sender = 0;
        endpoint->sender_va = 0;
        endpoint->recv_wait = 0;
        endpoint->recv_va = 0;
        endpoint->reply_pending = 0;
        endpoint->reply_to = 0;
        endpoint->reply_va = 0;
    }

    return cap_release(pid);
}

static long block_current(void) {
    int pid = process_current();
    if (pid <= 0) {
        return OA_IPC_EINVAL;
    }
    unsigned long *frame = (unsigned long *)process_frame(pid);
    if (frame) {
        frame[0] = 0;
    }
    process_block(pid, 0);
    int next = g_pick_hook ? g_pick_hook(pid) : process_next_runnable(pid);
    if (next <= 0) {
        if (g_idle_hook) {
            g_idle_hook();
        }
        process_wake(pid);
        return OA_IPC_EPIPE;
    }
    process_set_current(next);
    aspace_switch(process_aspace(next));
    syscall_set_switch_frame(process_frame(next));
    return 0;
}

long ipc_call(long ep, long msg_ptr) {
    int pid = process_current();
    unsigned int ep_index = (unsigned int)ep;
    if (ep_index == 0 || ep_index >= OA_IPC_MAX_ENDPOINTS) {
        return OA_IPC_EINVAL;
    }
    oa_ipc_msg_t msg;
    if (copy_from_user(&msg, (const void *)msg_ptr, sizeof(msg)) != 0) {
        return OA_IPC_EINVAL;
    }
    unsigned int token = msg.reserved;
    unsigned int rights = 0;
    if (cap_lookup(pid, OA_CAP_OBJ_ENDPOINT, ep_index, token,
                    &rights) != 0) {
        return OA_IPC_EINVAL;
    }
    ipc_endpoint_t *endpoint = &g_endpoints[ep_index];
    if (!endpoint->used) {
        return OA_IPC_EPIPE;
    }
    int owner = endpoint->owner;
    if (owner <= 0 ||
        (!process_is_runnable(owner) && !process_is_blocked(owner))) {
        return OA_IPC_EPIPE;
    }
    if (endpoint->has_msg) {
        return OA_IPC_EAGAIN;
    }

    msg.from = pid;
    msg.code = 0;
    msg.rights = rights;
    msg.reserved = token;
    endpoint->msg = msg;
    endpoint->has_msg = 1;
    endpoint->sender = pid;
    endpoint->sender_va = (unsigned long)msg_ptr;
    endpoint->oneway = 0;

    if (endpoint->recv_wait > 0) {
        int receiver = endpoint->recv_wait;
        unsigned long recv_va = endpoint->recv_va;
        oa_aspace_t current = aspace_current();
        if (aspace_switch(process_aspace(receiver)) == 0) {
            copy_to_user((void *)recv_va, &endpoint->msg,
                         sizeof(endpoint->msg));
            aspace_switch(current);
        }
        endpoint->recv_wait = 0;
        endpoint->has_msg = 0;
        endpoint->reply_pending = 1;
        endpoint->reply_to = pid;
        endpoint->reply_va = (unsigned long)msg_ptr;
        wake_task(receiver);
    } else {
        process_raise_event(owner, OA_IPC_EVENT);
    }

    return block_current();
}

/* One-way asynchronous send: queue the message and wake the endpoint owner
 * via OA_IPC_EVENT instead of blocking the sender for a reply. */
long ipc_send(long ep, long msg_ptr) {
    int pid = process_current();
    unsigned int ep_index = (unsigned int)ep;
    if (ep_index == 0 || ep_index >= OA_IPC_MAX_ENDPOINTS) {
        return OA_IPC_EINVAL;
    }
    oa_ipc_msg_t msg;
    if (copy_from_user(&msg, (const void *)msg_ptr, sizeof(msg)) != 0) {
        return OA_IPC_EINVAL;
    }
    unsigned int token = msg.reserved;
    unsigned int rights = 0;
    if (cap_lookup(pid, OA_CAP_OBJ_ENDPOINT, ep_index, token,
                    &rights) != 0) {
        return OA_IPC_EINVAL;
    }
    ipc_endpoint_t *endpoint = &g_endpoints[ep_index];
    if (!endpoint->used) {
        return OA_IPC_EPIPE;
    }
    int owner = endpoint->owner;
    if (owner <= 0 ||
        (!process_is_runnable(owner) && !process_is_blocked(owner))) {
        return OA_IPC_EPIPE;
    }
    if (endpoint->has_msg) {
        return OA_IPC_EAGAIN;
    }

    msg.from = pid;
    msg.code = 0;
    msg.rights = rights;
    msg.reserved = token;
    endpoint->msg = msg;
    endpoint->has_msg = 1;
    endpoint->sender = 0;
    endpoint->sender_va = 0;

    if (endpoint->recv_wait > 0) {
        int receiver = endpoint->recv_wait;
        unsigned long recv_va = endpoint->recv_va;
        oa_aspace_t current = aspace_current();
        if (aspace_switch(process_aspace(receiver)) == 0) {
            copy_to_user((void *)recv_va, &endpoint->msg,
                         sizeof(endpoint->msg));
            aspace_switch(current);
        }
        endpoint->recv_wait = 0;
        endpoint->has_msg = 0;
        endpoint->reply_pending = 0;
        endpoint->oneway = 0;
        wake_task(receiver);
    } else {
        endpoint->oneway = 1;
        process_raise_event(owner, OA_IPC_EVENT);
    }
    return 0;
}

long ipc_recv(long ep, long msg_ptr) {
    int pid = process_current();
    if (!cap_has(pid, OA_CAP_OBJ_ENDPOINT, (unsigned int)ep)) {
        return OA_IPC_EINVAL;
    }
    ipc_endpoint_t *endpoint = &g_endpoints[(unsigned int)ep];
    if (!endpoint->used || endpoint->owner != pid) {
        return OA_IPC_EINVAL;
    }
    if (!user_range_ok((const void *)msg_ptr, sizeof(oa_ipc_msg_t))) {
        return OA_IPC_EINVAL;
    }

    if (endpoint->has_msg) {
        if (copy_to_user((void *)msg_ptr, &endpoint->msg,
                         sizeof(oa_ipc_msg_t)) != 0) {
            return OA_IPC_EINVAL;
        }
        endpoint->has_msg = 0;
        if (endpoint->oneway) {
            endpoint->oneway = 0;
            endpoint->reply_pending = 0;
        } else {
            endpoint->reply_pending = 1;
            endpoint->reply_to = endpoint->sender;
            endpoint->reply_va = endpoint->sender_va;
        }
        process_take_events(pid, OA_IPC_EVENT);
        return 0;
    }

    endpoint->recv_wait = pid;
    endpoint->recv_va = (unsigned long)msg_ptr;
    return block_current();
}

long ipc_try_recv(long ep, long msg_ptr) {
    int pid = process_current();
    if (!cap_has(pid, OA_CAP_OBJ_ENDPOINT, (unsigned int)ep)) {
        return OA_IPC_EINVAL;
    }
    ipc_endpoint_t *endpoint = &g_endpoints[(unsigned int)ep];
    if (!endpoint->used || endpoint->owner != pid) {
        return OA_IPC_EINVAL;
    }
    if (!user_range_ok((const void *)msg_ptr, sizeof(oa_ipc_msg_t))) {
        return OA_IPC_EINVAL;
    }
    if (!endpoint->has_msg) {
        return OA_IPC_EAGAIN;
    }
    if (copy_to_user((void *)msg_ptr, &endpoint->msg,
                     sizeof(oa_ipc_msg_t)) != 0) {
        return OA_IPC_EINVAL;
    }
    endpoint->has_msg = 0;
    if (endpoint->oneway) {
        endpoint->oneway = 0;
        endpoint->reply_pending = 0;
    } else {
        endpoint->reply_pending = 1;
        endpoint->reply_to = endpoint->sender;
        endpoint->reply_va = endpoint->sender_va;
    }
    process_take_events(pid, OA_IPC_EVENT);
    return 0;
}

long ipc_reply(long msg_ptr) {
    int pid = process_current();
    for (int ep = 1; ep < OA_IPC_MAX_ENDPOINTS; ep++) {
        ipc_endpoint_t *endpoint = &g_endpoints[ep];
        if (!endpoint->used || endpoint->owner != pid ||
            !endpoint->reply_pending) {
            continue;
        }
        oa_ipc_msg_t reply;
        if (copy_from_user(&reply, (const void *)msg_ptr, sizeof(reply)) != 0) {
            return OA_IPC_EINVAL;
        }
        int sender = endpoint->reply_to;
        unsigned long sender_va = endpoint->reply_va;
        oa_aspace_t current = aspace_current();
        if (sender > 0 && process_aspace(sender) &&
            aspace_switch(process_aspace(sender)) == 0) {
            copy_to_user((void *)sender_va, &reply, sizeof(reply));
            aspace_switch(current);
        }
        endpoint->reply_pending = 0;
        wake_task(sender);
        return 0;
    }
    return OA_IPC_EINVAL;
}
