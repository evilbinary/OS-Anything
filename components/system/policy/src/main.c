/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * EL0 policy service process.  Phase-1 IPC check is restricted to root
 * trusted PEP callers; user-facing role resolution stays in identity/session.
 */

#include "runtime.h"
#include "service_client.h"
#include "policy.h"
#include "oa_auth_wire.h"

#include <string.h>

static int handle_policy(oa_ipc_msg_t *msg) {
    if (msg->label != OA_PLW_OP_CHECK) {
        return OA_AUTH_EINVAL;
    }
    if (msg->uid != 0) {
        return OA_AUTH_EPERM;
    }
    uint32_t target_uid = (uint32_t)msg->words[0];
    uint32_t action = (uint32_t)msg->words[1];
    uint32_t flags = (uint32_t)msg->words[2];
    oa_principal_t actor;
    actor.uid = (uint32_t)msg->words[3];
    actor.role = (uint32_t)msg->words[4];
    actor.session_id = (uint32_t)msg->words[5];
    oa_policy_decision_t decision = OA_POLICY_DENY;
    char reason[64];
    int rc = policy_check(&actor, action, target_uid, flags, &decision,
                          reason, sizeof(reason));
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    msg->words[0] = decision;
    oa_wire_put_text(msg->words, 1, 2, reason);
    return 0;
}

int main(void) {
    if (policy_init(0) != OA_AUTH_OK) {
        rt_exit(1);
    }
    if (oa_service_register_rights("policy", 1, OA_EP_POLICY,
                                   OA_AUTH_RIGHT_BASIC) < 0) {
        rt_exit(1);
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_POLICY, &msg) < 0) {
            break;
        }
        msg.code = handle_policy(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
