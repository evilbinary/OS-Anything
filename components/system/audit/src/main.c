/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * EL0 audit service process.  Accepts compact event records, keeps an
 * in-memory ring via audit core, and allows root-only last-event inspection
 * for QEMU verification.
 */

#include "runtime.h"
#include "service_client.h"
#include "audit.h"
#include "oa_auth_wire.h"

#include <string.h>

static oa_audit_event_t g_last;
static int g_has_last;
static uint64_t g_tick;

static uint64_t next_tick(void) {
    g_tick += 1000;
    return g_tick;
}

static int handle_audit(oa_ipc_msg_t *msg) {
    switch ((unsigned int)msg->label) {
    case OA_AUW_OP_EMIT: {
        oa_audit_event_t event;
        memset(&event, 0, sizeof(event));
        uint32_t actor_uid = (uint32_t)msg->words[0];
        uint32_t actor_role = (uint32_t)msg->words[1];
        event.session_id = (uint32_t)msg->words[2];
        event.target_uid = (uint32_t)msg->words[3];
        unsigned long la = msg->words[4];
        event.level = (uint16_t)(la & 0xffffu);
        event.action = (uint16_t)((la >> 16) & 0xffffu);
        event.result = (uint16_t)msg->words[5];
        if (msg->uid != 0) {
            /* Non-root callers cannot claim another actor. */
            event.actor_uid = msg->uid;
            event.actor_role = OA_ROLE_STANDARD;
        } else {
            event.actor_uid = actor_uid;
            event.actor_role = actor_role;
        }
        event.pid = (int32_t)msg->from;
        event.timestamp_ms = next_tick();
        oa_wire_get_text(msg->words, 6, 2, event.resource,
                         sizeof(event.resource));
        oa_wire_get_text(msg->words, 8, 2, event.reason,
                         sizeof(event.reason));
        int rc = audit_emit(&event);
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        g_last = event;
        g_has_last = 1;
        return 0;
    }
    case OA_AUW_OP_COUNT:
        msg->words[0] = (unsigned long)audit_count();
        return 0;
    case OA_AUW_OP_LAST:
        if (msg->uid != 0) {
            return OA_AUTH_EPERM;
        }
        if (!g_has_last) {
            msg->words[0] = 0;
            msg->words[1] = (unsigned long)audit_count();
            return 0;
        }
        msg->words[0] = 1;
        msg->words[1] = (unsigned long)audit_count();
        msg->words[2] = (unsigned long)g_last.action |
                        ((unsigned long)g_last.result << 16);
        msg->words[3] = g_last.level;
        msg->words[4] = g_last.actor_uid;
        msg->words[5] = g_last.target_uid;
        msg->words[6] = g_last.session_id;
        return 0;
    default:
        return OA_AUTH_EINVAL;
    }
}

int main(void) {
    if (audit_init(0) != OA_AUTH_OK) {
        rt_exit(1);
    }
    if (oa_service_register_rights("audit", 1, OA_EP_AUDIT,
                                   OA_AUTH_RIGHT_ALL) < 0) {
        rt_exit(1);
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_AUDIT, &msg) < 0) {
            break;
        }
        msg.code = handle_audit(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
