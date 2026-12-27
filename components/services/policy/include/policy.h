/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Policy / authz core: a transport-neutral, pluggable authorization
 * decision contract.  Built-in RBAC-lite models semantic actions; DAC/ACL
 * stay at object services (VFS/xserver) and kernel caps stay in kernel/cap.
 */

#ifndef OA_POLICY_H
#define OA_POLICY_H

#include <stdint.h>

#include "oa_auth_types.h"

#define OA_POLICY_MAX_BACKENDS 8

typedef enum {
    OA_ACT_NONE = 0,
    OA_ACT_USER_ADMIN,          /* create/update/delete account, admin PIN reset */
    OA_ACT_USER_SET_PIN_SELF,   /* change own PIN */
    OA_ACT_SYSTEM_SETTINGS,     /* global settings */
    OA_ACT_APP_INSTALL,         /* install/remove applications */
    OA_ACT_TASK_KILL_OTHER,     /* kill another uid's process */
    OA_ACT_WINDOW_CONTROL_OTHER,/* move/close/focus another session window */
    OA_ACT_SCREENSHOT_OTHER,    /* capture another session's screen */
    OA_ACT_AUDIT_READ,          /* query audit log */
    OA_ACT_GUEST_START,         /* start guest session */
    OA_ACT_FILE_READ,           /* reserved for future dynamic file policy */
    OA_ACT_FILE_WRITE,
    OA_ACT_FILE_EXEC,
    OA_ACT_FILE_DELETE,
    OA_ACT_MAX
} oa_policy_action_t;

typedef enum {
    OA_POLICY_DENY = 0,
    OA_POLICY_ALLOW = 1
} oa_policy_decision_t;

typedef enum {
    OA_AUTHZ_ABSTAIN = 0,       /* backend not applicable / no rule */
    OA_AUTHZ_ALLOW = 1,
    OA_AUTHZ_DENY = 2
} oa_authz_result_t;

#define OA_AUTHZ_RES_NONE 0u
#define OA_AUTHZ_RES_ACTION 1u
#define OA_AUTHZ_RES_FILE 2u
#define OA_AUTHZ_RES_WINDOW 3u
#define OA_AUTHZ_RES_PROCESS 4u
#define OA_AUTHZ_RES_USER 5u

typedef struct {
    uint32_t subject_uid;       /* must come from trusted IPC/process */
    uint32_t subject_role;      /* verified principal role, not app supplied */
    uint32_t session_id;
    uint32_t target_uid;        /* resource owner, optional */
    uint32_t action;            /* oa_policy_action_t or model-specific */
    uint32_t resource_type;     /* OA_AUTHZ_RES_* */
    const char *resource;       /* path / object id, backend-owned lookup */
    uint32_t flags;
} oa_authz_request_t;

typedef struct oa_authz_backend_ops {
    const char *id;             /* "rbac" / "acl" / "mac" ... */
    int (*check)(const oa_authz_request_t *req,
                 oa_authz_result_t *result,
                 char *reason, unsigned long reason_cap);
} oa_authz_backend_ops_t;

/*
 * Initialize/reset policy state and built-in backends (RBAC-lite).
 * store_path is reserved for a future /system/policy.json loader.
 */
int policy_init(const char *store_path);

/*
 * Built-in semantic policy check used by trusted PEPs.  Returns 0 and writes
 * ALLOW/DENY; returns negative only for invalid arguments.
 */
int policy_check(const oa_principal_t *actor,
                 uint32_t action,
                 uint32_t resource_uid,
                 uint32_t flags,
                 oa_policy_decision_t *decision,
                 char *reason, unsigned long reason_cap);

/*
 * Register a policy backend implementing the unified authz contract.
 * Built-in RBAC is registered by policy_init().  Returns 0 on success,
 * OA_AUTH_EINVAL / OA_AUTH_EBUSY / OA_AUTH_ENOSPC on failure.
 */
int authz_register_backend(const oa_authz_backend_ops_t *ops);

/*
 * Evaluate all registered backends.  A DENY from any backend wins; otherwise
 * an ALLOW from any applicable backend allows; no applicable allow is denied.
 * Backend errors and unknown results fail closed.
 */
int authz_check(const oa_authz_request_t *req,
                oa_authz_result_t *result,
                char *reason, unsigned long reason_cap);

const char *policy_action_name(uint32_t action);
const char *policy_role_name(uint32_t role);

#endif
