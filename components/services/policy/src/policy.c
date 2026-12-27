/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Policy / authz core implementation.
 */

#include "policy.h"

#include <string.h>

static oa_authz_backend_ops_t g_backends[OA_POLICY_MAX_BACKENDS];
static int g_backend_count;

static int set_result(oa_authz_result_t *result, char *reason,
                      unsigned long reason_cap, oa_authz_result_t value,
                      const char *text) {
    if (result) {
        *result = value;
    }
    if (reason && reason_cap) {
        if (text) {
            strncpy(reason, text, reason_cap - 1);
            reason[reason_cap - 1] = 0;
        } else {
            reason[0] = 0;
        }
    }
    return OA_AUTH_OK;
}

static int rbac_check(const oa_authz_request_t *req,
                      oa_authz_result_t *result,
                      char *reason, unsigned long reason_cap) {
    if (!req || !result) {
        return OA_AUTH_EINVAL;
    }
    uint32_t action = req->action;
    if (action < (uint32_t)OA_ACT_USER_ADMIN ||
        action >= (uint32_t)OA_ACT_MAX) {
        return set_result(result, reason, reason_cap, OA_AUTHZ_ABSTAIN,
                          "rbac_not_applicable");
    }
    if (action >= (uint32_t)OA_ACT_FILE_READ) {
        /* File ownership is enforced by VFS DAC/ACL; RBAC does not decide it. */
        return set_result(result, reason, reason_cap, OA_AUTHZ_ABSTAIN,
                          "file_use_dac");
    }

    int root = req->subject_uid == OA_UID_ROOT;
    uint32_t role = req->subject_role;
    if (!root && !oa_auth_role_valid(role)) {
        return set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                          "invalid_role");
    }
    if (action == (uint32_t)OA_ACT_USER_SET_PIN_SELF &&
        req->target_uid != 0 && req->target_uid != req->subject_uid) {
        return set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                          "self_only");
    }
    if (root || role == (uint32_t)OA_ROLE_ADMIN) {
        return set_result(result, reason, reason_cap, OA_AUTHZ_ALLOW,
                          root ? "root_allow" : "admin_allow");
    }
    if (role == (uint32_t)OA_ROLE_STANDARD) {
        if (action == (uint32_t)OA_ACT_USER_SET_PIN_SELF ||
            action == (uint32_t)OA_ACT_GUEST_START) {
            return set_result(result, reason, reason_cap, OA_AUTHZ_ALLOW,
                              "standard_allow");
        }
        return set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                          "role_denied");
    }
    return set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                      "guest_denied");
}

static const oa_authz_backend_ops_t g_rbac_backend = {
    .id = "rbac",
    .check = rbac_check,
};

int policy_init(const char *store_path) {
    (void)store_path;
    g_backend_count = 0;
    for (int i = 0; i < OA_POLICY_MAX_BACKENDS; i++) {
        g_backends[i].id = 0;
        g_backends[i].check = 0;
    }
    return authz_register_backend(&g_rbac_backend);
}

int authz_register_backend(const oa_authz_backend_ops_t *ops) {
    if (!ops || !ops->id || !ops->id[0] || !ops->check) {
        return OA_AUTH_EINVAL;
    }
    for (int i = 0; i < g_backend_count; i++) {
        if (strcmp(g_backends[i].id, ops->id) == 0) {
            return OA_AUTH_EBUSY;
        }
    }
    if (g_backend_count >= OA_POLICY_MAX_BACKENDS) {
        return OA_AUTH_ENOSPC;
    }
    g_backends[g_backend_count] = *ops;
    g_backend_count++;
    return OA_AUTH_OK;
}

int authz_check(const oa_authz_request_t *req,
                oa_authz_result_t *result,
                char *reason, unsigned long reason_cap) {
    if (!req || !result) {
        return OA_AUTH_EINVAL;
    }
    if (reason && reason_cap) {
        reason[0] = 0;
    }
    int allowed = 0;
    for (int i = 0; i < g_backend_count; i++) {
        oa_authz_result_t one = OA_AUTHZ_ABSTAIN;
        char one_reason[64];
        one_reason[0] = 0;
        int rc = g_backends[i].check(req, &one, one_reason,
                                     sizeof(one_reason));
        if (rc < 0) {
            set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                       "backend_error");
            return OA_AUTH_OK;
        }
        if (one == OA_AUTHZ_ALLOW) {
            allowed = 1;
            continue;
        }
        if (one == OA_AUTHZ_DENY) {
            set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                       one_reason[0] ? one_reason : "denied");
            return OA_AUTH_OK;
        }
        if (one != OA_AUTHZ_ABSTAIN) {
            set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                       "invalid_result");
            return OA_AUTH_OK;
        }
    }
    if (allowed) {
        return set_result(result, reason, reason_cap, OA_AUTHZ_ALLOW,
                          "allowed");
    }
    return set_result(result, reason, reason_cap, OA_AUTHZ_DENY,
                      "no_applicable_allow");
}

int policy_check(const oa_principal_t *actor,
                 uint32_t action,
                 uint32_t resource_uid,
                 uint32_t flags,
                 oa_policy_decision_t *decision,
                 char *reason, unsigned long reason_cap) {
    if (!actor || !decision) {
        return OA_AUTH_EINVAL;
    }
    *decision = OA_POLICY_DENY;
    oa_authz_request_t req;
    req.subject_uid = actor->uid;
    req.subject_role = actor->role;
    req.session_id = actor->session_id;
    req.target_uid = resource_uid;
    req.action = action;
    req.resource_type = OA_AUTHZ_RES_ACTION;
    req.resource = 0;
    req.flags = flags;
    oa_authz_result_t result = OA_AUTHZ_DENY;
    int rc = authz_check(&req, &result, reason, reason_cap);
    if (rc < 0) {
        return rc;
    }
    *decision = result == OA_AUTHZ_ALLOW ? OA_POLICY_ALLOW : OA_POLICY_DENY;
    return OA_AUTH_OK;
}

const char *policy_action_name(uint32_t action) {
    switch (action) {
    case OA_ACT_NONE:
        return "none";
    case OA_ACT_USER_ADMIN:
        return "user_admin";
    case OA_ACT_USER_SET_PIN_SELF:
        return "user_set_pin_self";
    case OA_ACT_SYSTEM_SETTINGS:
        return "system_settings";
    case OA_ACT_APP_INSTALL:
        return "app_install";
    case OA_ACT_TASK_KILL_OTHER:
        return "task_kill_other";
    case OA_ACT_WINDOW_CONTROL_OTHER:
        return "window_control_other";
    case OA_ACT_SCREENSHOT_OTHER:
        return "screenshot_other";
    case OA_ACT_AUDIT_READ:
        return "audit_read";
    case OA_ACT_GUEST_START:
        return "guest_start";
    case OA_ACT_FILE_READ:
        return "file_read";
    case OA_ACT_FILE_WRITE:
        return "file_write";
    case OA_ACT_FILE_EXEC:
        return "file_exec";
    case OA_ACT_FILE_DELETE:
        return "file_delete";
    default:
        return "unknown";
    }
}

const char *policy_role_name(uint32_t role) {
    switch (role) {
    case OA_ROLE_STANDARD:
        return "standard";
    case OA_ROLE_ADMIN:
        return "admin";
    case OA_ROLE_GUEST:
        return "guest";
    default:
        return "unknown";
    }
}
