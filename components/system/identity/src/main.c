/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * EL0 identity service process.  Marshals the compact oa_auth_wire protocol
 * onto identity core.  Account management derives the actor from the active
 * session (bound to kernel-filled msg->uid), never from self-declared roles.
 */

#include "mk.h"
#include "identity.h"
#include "policy.h"
#include "oa_auth_wire.h"

#include <string.h>

static int session_owner_ok(const mk_msg_t *msg, uint32_t session_id,
                            oa_session_t *out) {
    oa_session_t session;
    if (identity_session_get(session_id, &session) != OA_AUTH_OK ||
        session.state == OA_SESSION_ENDED) {
        return 0;
    }
    if (msg->uid != 0 && msg->uid != session.uid) {
        return 0;
    }
    if (out) {
        *out = session;
    }
    return 1;
}

static int active_actor(const mk_msg_t *msg, uint32_t session_id,
                        oa_principal_t *actor) {
    oa_session_t session;
    if (!session_owner_ok(msg, session_id, &session) ||
        session.state != OA_SESSION_ACTIVE) {
        return -1;
    }
    return identity_principal_from_session(session_id, actor) == OA_AUTH_OK
               ? 0
               : -1;
}

static int reply_principal(mk_msg_t *msg, const oa_principal_t *p) {
    msg->words[0] = p->uid;
    msg->words[1] = p->role;
    msg->words[2] = p->session_id;
    return 0;
}

static int handle_identity(mk_msg_t *msg) {
    switch ((unsigned int)msg->label) {
    case OA_IDW_OP_AUTHENTICATE: {
        char name[OA_IDENTITY_NAME_MAX];
        char pin[32];
        oa_wire_get_text(msg->words, 0, 4, name, sizeof(name));
        oa_wire_get_text(msg->words, 4, 4, pin, sizeof(pin));
        oa_principal_t principal;
        uint32_t sid = 0;
        int rc = identity_authenticate(name, pin, &principal, &sid);
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        return reply_principal(msg, &principal);
    }
    case OA_IDW_OP_SESSION_GET: {
        uint32_t sid = (uint32_t)msg->words[0];
        oa_session_t session;
        if (!session_owner_ok(msg, sid, &session)) {
            return OA_AUTH_EPERM;
        }
        msg->words[0] = session.state;
        msg->words[1] = session.uid;
        msg->words[2] = session.role;
        msg->words[3] = session.guest;
        msg->words[4] = session.auth_method;
        msg->words[5] = session.created_at;
        msg->words[6] = session.locked_at;
        return 0;
    }
    case OA_IDW_OP_SESSION_LOCK: {
        uint32_t sid = (uint32_t)msg->words[0];
        if (!session_owner_ok(msg, sid, 0)) {
            return OA_AUTH_EPERM;
        }
        return identity_session_lock(sid);
    }
    case OA_IDW_OP_SESSION_UNLOCK: {
        uint32_t sid = (uint32_t)msg->words[0];
        char pin[16];
        if (!session_owner_ok(msg, sid, 0)) {
            return OA_AUTH_EPERM;
        }
        oa_wire_get_text(msg->words, 1, 2, pin, sizeof(pin));
        oa_principal_t principal;
        int rc = identity_session_unlock(sid, pin, &principal);
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        return reply_principal(msg, &principal);
    }
    case OA_IDW_OP_SESSION_LOGOUT: {
        uint32_t sid = (uint32_t)msg->words[0];
        if (!session_owner_ok(msg, sid, 0)) {
            return OA_AUTH_EPERM;
        }
        return identity_session_logout(sid);
    }
    case OA_IDW_OP_USER_CREATE: {
        uint32_t sid = (uint32_t)msg->words[0];
        uint32_t new_uid = (uint32_t)msg->words[1];
        unsigned long flags = msg->words[2];
        char name[16];
        char pin[16];
        oa_principal_t actor;
        if (active_actor(msg, sid, &actor) != 0) {
            return OA_AUTH_EPERM;
        }
        oa_wire_get_text(msg->words, 3, 2, name, sizeof(name));
        oa_wire_get_text(msg->words, 5, 2, pin, sizeof(pin));
        oa_user_t user;
        memset(&user, 0, sizeof(user));
        user.uid = new_uid;
        strncpy(user.name, name, sizeof(user.name) - 1);
        strncpy(user.display, name, sizeof(user.display) - 1);
        user.role = (uint8_t)(flags & 0xffu);
        user.auto_login = (uint8_t)((flags >> 8) & 0xffu);
        return identity_user_create(&actor, &user, pin);
    }
    case OA_IDW_OP_USER_SET_PIN: {
        uint32_t sid = (uint32_t)msg->words[0];
        uint32_t target = (uint32_t)msg->words[1];
        char pin[16];
        oa_principal_t actor;
        if (active_actor(msg, sid, &actor) != 0) {
            return OA_AUTH_EPERM;
        }
        oa_wire_get_text(msg->words, 2, 2, pin, sizeof(pin));
        return identity_user_set_pin(&actor, target, pin);
    }
    default:
        return OA_AUTH_EINVAL;
    }
}

int main(void) {
    if (policy_init(0) != OA_AUTH_OK || identity_init(0) != OA_AUTH_OK) {
        mk_exit(1);
    }
    if (mk_service_register("identity", 1, MK_EP_IDENTITY) < 0) {
        mk_exit(1);
    }
    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_IDENTITY, &msg) < 0) {
            break;
        }
        msg.code = handle_identity(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
