/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * Microkernel endpoint IPC.  This component owns the endpoint table, message
 * queues, endpoint capabilities and blocking/wakeup decisions.  It is
 * replaceable through ipc.v1; the privileged kernel only dispatches syscalls.
 */

#include "ipc.h"
#include "aspace.h"
#include "cap.h"
#include "process.h"
#include "string.h"
#include "syscall.h"
#include "usercopy.h"

#define OA_IPC_QUEUE 128
#define OA_IPC_REPLY_STACK 8

static void fail_waiter(int pid, int code);

typedef struct {
    oa_ipc_msg_t msg;
    int sender;
    unsigned long sender_va;
    int oneway;
} ipc_msg_t;

typedef struct {
    int used;
    int owner;
    ipc_msg_t queue[OA_IPC_QUEUE];
    int head;
    int tail;
    int count;
    int recv_wait;
    unsigned long recv_va;
    int reply_count;
    int reply_to[OA_IPC_REPLY_STACK];
    unsigned long reply_va[OA_IPC_REPLY_STACK];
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

static void endpoint_clear(ipc_endpoint_t *endpoint) {
    memset(endpoint, 0, sizeof(*endpoint));
}

static void reply_push(ipc_endpoint_t *endpoint, int sender,
                       unsigned long va) {
    if (sender <= 0) {
        return;
    }
    if (endpoint->reply_count >= OA_IPC_REPLY_STACK) {
        fail_waiter(sender, OA_IPC_EPIPE);
        return;
    }
    int index = endpoint->reply_count++;
    endpoint->reply_to[index] = sender;
    endpoint->reply_va[index] = va;
}

static void reply_drop_sender(ipc_endpoint_t *endpoint, int pid) {
    int out = 0;
    for (int i = 0; i < endpoint->reply_count; i++) {
        if (endpoint->reply_to[i] == pid) {
            continue;
        }
        endpoint->reply_to[out] = endpoint->reply_to[i];
        endpoint->reply_va[out] = endpoint->reply_va[i];
        out++;
    }
    endpoint->reply_count = out;
}

static int endpoint_push(ipc_endpoint_t *endpoint, const oa_ipc_msg_t *msg,
                         int sender, unsigned long sender_va, int oneway) {
    if (endpoint->count >= OA_IPC_QUEUE) {
        return OA_IPC_EAGAIN;
    }
    ipc_msg_t *entry = &endpoint->queue[endpoint->tail];
    entry->msg = *msg;
    entry->sender = oneway ? 0 : sender;
    entry->sender_va = oneway ? 0 : sender_va;
    entry->oneway = oneway;
    endpoint->tail = (endpoint->tail + 1) % OA_IPC_QUEUE;
    endpoint->count++;
    return 0;
}

static int endpoint_pop(ipc_endpoint_t *endpoint, ipc_msg_t *out) {
    if (endpoint->count <= 0) {
        return OA_IPC_EAGAIN;
    }
    *out = endpoint->queue[endpoint->head];
    endpoint->head = (endpoint->head + 1) % OA_IPC_QUEUE;
    endpoint->count--;
    return 0;
}

int ipc_init(void) {
    for (int i = 0; i < OA_IPC_MAX_ENDPOINTS; i++) {
        endpoint_clear(&g_endpoints[i]);
    }
    return 0;
}

int ipc_create(unsigned int ep, int owner) {
    if (ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS || owner <= 0) {
        return OA_IPC_EINVAL;
    }
    ipc_endpoint_t *endpoint = &g_endpoints[ep];
    (void)cap_revoke_object(OA_CAP_OBJ_ENDPOINT, ep);
    endpoint_clear(endpoint);
    endpoint->used = 1;
    endpoint->owner = owner;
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
    process_set_result(pid, (unsigned long)code);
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
        if (!endpoint->used) {
            continue;
        }
        if (endpoint->count > 0) {
            ipc_msg_t kept[OA_IPC_QUEUE];
            int kept_count = 0;
            for (int i = 0; i < endpoint->count; i++) {
                ipc_msg_t entry =
                    endpoint->queue[(endpoint->head + i) % OA_IPC_QUEUE];
                if (!entry.oneway && entry.sender == pid) {
                    continue;
                }
                kept[kept_count++] = entry;
            }
            endpoint->head = 0;
            endpoint->tail = kept_count % OA_IPC_QUEUE;
            endpoint->count = kept_count;
            for (int i = 0; i < kept_count; i++) {
                endpoint->queue[i] = kept[i];
            }
        }
        reply_drop_sender(endpoint, pid);
        if (endpoint->recv_wait == pid) {
            endpoint->recv_wait = 0;
            endpoint->recv_va = 0;
        }
        if (endpoint->owner != pid) {
            continue;
        }
        for (int i = 0; i < endpoint->count; i++) {
            ipc_msg_t *entry =
                &endpoint->queue[(endpoint->head + i) % OA_IPC_QUEUE];
            if (!entry->oneway && entry->sender > 0) {
                fail_waiter(entry->sender, OA_IPC_EPIPE);
            }
        }
        for (int i = 0; i < endpoint->reply_count; i++) {
            if (endpoint->reply_to[i] > 0) {
                fail_waiter(endpoint->reply_to[i], OA_IPC_EPIPE);
            }
        }
        (void)cap_revoke_object(OA_CAP_OBJ_ENDPOINT, (unsigned int)ep);
        endpoint_clear(endpoint);
    }
    return cap_release(pid);
}

static long block_current(void) {
    int pid = process_current();
    if (pid <= 0) {
        return OA_IPC_EINVAL;
    }
    process_set_result(pid, 0);
    process_block(pid, 0);
    int next = g_pick_hook ? g_pick_hook(pid) : process_next_runnable(pid);
    if (next <= 0) {
        if (g_idle_hook) {
            g_idle_hook();
        }
        process_wake(pid);
        return OA_IPC_EPIPE;
    }
    syscall_set_switch_frame(process_switch_to(next));
    return 0;
}

/* Copy the queue head to a blocked receiver and wake it. */
static void deliver_waiter(ipc_endpoint_t *endpoint) {
    int receiver = endpoint->recv_wait;
    unsigned long recv_va = endpoint->recv_va;
    ipc_msg_t entry;
    if (receiver <= 0 || endpoint_pop(endpoint, &entry) != 0) {
        return;
    }
    oa_aspace_t current = aspace_current();
    if (aspace_switch(process_aspace(receiver)) == 0) {
        copy_to_user((void *)recv_va, &entry.msg, sizeof(entry.msg));
        aspace_switch(current);
    }
    endpoint->recv_wait = 0;
    endpoint->recv_va = 0;
    if (!entry.oneway) {
        reply_push(endpoint, entry.sender, entry.sender_va);
    }
    wake_task(receiver);
}

static long ipc_send_common(long ep, long msg_ptr, int oneway) {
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
    if (endpoint->count >= OA_IPC_QUEUE) {
        return OA_IPC_EAGAIN;
    }
    if (msg.cap != 0) {
        int newcap = cap_transfer(pid, owner, msg.cap, 0);
        if (newcap < 0) {
            return newcap;
        }
        msg.cap = (unsigned int)newcap;
    }
    int sender_uid = process_uid(pid);
    msg.from = pid;
    msg.uid = sender_uid < 0 ? 0U : (unsigned int)sender_uid;
    msg.code = 0;
    msg.rights = rights;
    msg.reserved = token;
    int rc = endpoint_push(endpoint, &msg, pid, (unsigned long)msg_ptr,
                           oneway);
    if (rc != 0) {
        return rc;
    }
    if (endpoint->recv_wait > 0) {
        deliver_waiter(endpoint);
    } else {
        process_raise_event(owner, OA_IPC_EVENT);
    }
    return 0;
}

long ipc_call(long ep, long msg_ptr) {
    long rc = ipc_send_common(ep, msg_ptr, 0);
    if (rc != 0) {
        return rc;
    }
    return block_current();
}

/* One-way asynchronous send: queue the message and wake the endpoint owner
 * via OA_IPC_EVENT instead of blocking the sender for a reply. */
long ipc_send(long ep, long msg_ptr) {
    return ipc_send_common(ep, msg_ptr, 1);
}

int ipc_kernel_post_async(unsigned int ep, unsigned long label,
                          const char *text, unsigned long len) {
    if (!text || len == 0 || ep == 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return OA_IPC_EINVAL;
    }
    ipc_endpoint_t *endpoint = &g_endpoints[ep];
    if (!endpoint->used || endpoint->owner <= 0) {
        return OA_IPC_EPIPE;
    }
    if (endpoint->count >= OA_IPC_QUEUE) {
        return OA_IPC_EAGAIN;
    }
    unsigned long max = (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long);
    if (len > max) {
        len = max;
    }
    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = label;
    msg.words[0] = len;
    memcpy(&msg.words[1], text, len);
    int rc = endpoint_push(endpoint, &msg, 0, 0, 1);
    if (rc == 0) {
        if (endpoint->recv_wait > 0) {
            deliver_waiter(endpoint);
        } else {
            process_raise_event(endpoint->owner, OA_IPC_EVENT);
        }
    }
    return rc;
}

static long ipc_recv_common(long ep, long msg_ptr, int block) {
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
    if (endpoint->count > 0) {
        ipc_msg_t entry;
        if (endpoint_pop(endpoint, &entry) != 0) {
            return OA_IPC_EAGAIN;
        }
        if (copy_to_user((void *)msg_ptr, &entry.msg,
                         sizeof(oa_ipc_msg_t)) != 0) {
            return OA_IPC_EINVAL;
        }
        if (!entry.oneway) {
            reply_push(endpoint, entry.sender, entry.sender_va);
        }
        process_take_events(pid, OA_IPC_EVENT);
        return 0;
    }
    if (!block) {
        return OA_IPC_EAGAIN;
    }
    endpoint->recv_wait = pid;
    endpoint->recv_va = (unsigned long)msg_ptr;
    return block_current();
}

long ipc_recv(long ep, long msg_ptr) {
    return ipc_recv_common(ep, msg_ptr, 1);
}

long ipc_try_recv(long ep, long msg_ptr) {
    return ipc_recv_common(ep, msg_ptr, 0);
}

long ipc_reply(long msg_ptr) {
    int pid = process_current();
    for (int ep = 1; ep < OA_IPC_MAX_ENDPOINTS; ep++) {
        ipc_endpoint_t *endpoint = &g_endpoints[ep];
        if (!endpoint->used || endpoint->owner != pid ||
            endpoint->reply_count <= 0) {
            continue;
        }
        oa_ipc_msg_t reply;
        if (copy_from_user(&reply, (const void *)msg_ptr, sizeof(reply)) != 0) {
            return OA_IPC_EINVAL;
        }
        reply.cap = 0;
        int index = endpoint->reply_count - 1;
        int sender = endpoint->reply_to[index];
        unsigned long sender_va = endpoint->reply_va[index];
        endpoint->reply_count = index;
        oa_aspace_t current = aspace_current();
        if (sender > 0 && process_aspace(sender) &&
            aspace_switch(process_aspace(sender)) == 0) {
            copy_to_user((void *)sender_va, &reply, sizeof(reply));
            aspace_switch(current);
        }
        wake_task(sender);
        return 0;
    }
    return OA_IPC_EINVAL;
}
