/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host tests for policy / authz core.
 */

#include <stdio.h>
#include <string.h>

#include "policy.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static oa_principal_t make_actor(uint32_t uid, uint32_t role) {
    oa_principal_t actor;
    actor.uid = uid;
    actor.role = role;
    actor.session_id = 1;
    return actor;
}

static int expect_check(const oa_principal_t *actor, uint32_t action,
                        uint32_t target_uid, oa_policy_decision_t want) {
    oa_policy_decision_t decision = (oa_policy_decision_t)99;
    char reason[64];
    int rc = policy_check(actor, action, target_uid, 0, &decision, reason,
                          sizeof(reason));
    if (rc != 0 || decision != want) {
        printf("FAIL policy_check action=%u rc=%d decision=%d want=%d "
               "reason=%s\n",
               action, rc, (int)decision, (int)want, reason);
        failures++;
        return 0;
    }
    return 1;
}

static oa_authz_result_t g_custom_result;
static int g_custom_calls;

static int custom_allow_100(const oa_authz_request_t *req,
                            oa_authz_result_t *result,
                            char *reason, unsigned long reason_cap) {
    g_custom_calls++;
    if (req->action != 100) {
        if (result) {
            *result = OA_AUTHZ_ABSTAIN;
        }
        return 0;
    }
    if (result) {
        *result = OA_AUTHZ_ALLOW;
    }
    if (reason && reason_cap) {
        snprintf(reason, reason_cap, "custom_allow");
    }
    return 0;
}

static int custom_deny_100(const oa_authz_request_t *req,
                           oa_authz_result_t *result,
                           char *reason, unsigned long reason_cap) {
    if (req->action != 100) {
        if (result) {
            *result = OA_AUTHZ_ABSTAIN;
        }
        return 0;
    }
    if (result) {
        *result = OA_AUTHZ_DENY;
    }
    if (reason && reason_cap) {
        snprintf(reason, reason_cap, "custom_deny");
    }
    return 0;
}

static int custom_always(const oa_authz_request_t *req,
                         oa_authz_result_t *result,
                         char *reason, unsigned long reason_cap) {
    (void)reason;
    (void)reason_cap;
    if (req->action == 200) {
        *result = OA_AUTHZ_ALLOW;
    } else {
        *result = g_custom_result;
    }
    return 0;
}

static int custom_error(const oa_authz_request_t *req,
                        oa_authz_result_t *result,
                        char *reason, unsigned long reason_cap) {
    (void)req;
    (void)result;
    (void)reason;
    (void)reason_cap;
    return -5;
}

static int custom_invalid(const oa_authz_request_t *req,
                          oa_authz_result_t *result,
                          char *reason, unsigned long reason_cap) {
    (void)req;
    (void)reason;
    (void)reason_cap;
    *result = (oa_authz_result_t)7;
    return 0;
}

static void test_builtin_rbac(void) {
    CHECK(policy_init(0) == OA_AUTH_OK);
    oa_principal_t root = make_actor(OA_UID_ROOT, OA_ROLE_STANDARD);
    oa_principal_t admin = make_actor(1000, OA_ROLE_ADMIN);
    oa_principal_t std = make_actor(1001, OA_ROLE_STANDARD);
    oa_principal_t guest = make_actor(OA_UID_GUEST, OA_ROLE_GUEST);

    oa_policy_decision_t decision = OA_POLICY_DENY;
    char reason[64];
    CHECK(policy_check(0, OA_ACT_APP_INSTALL, 0, 0, &decision, reason,
                       sizeof(reason)) == OA_AUTH_EINVAL);
    CHECK(policy_check(&admin, OA_ACT_APP_INSTALL, 0, 0, 0, reason,
                       sizeof(reason)) == OA_AUTH_EINVAL);

    CHECK(expect_check(&root, OA_ACT_USER_ADMIN, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&root, OA_ACT_APP_INSTALL, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&root, OA_ACT_SYSTEM_SETTINGS, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&root, OA_ACT_AUDIT_READ, 0, OA_POLICY_ALLOW));

    CHECK(expect_check(&admin, OA_ACT_USER_ADMIN, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_APP_INSTALL, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_SYSTEM_SETTINGS, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_TASK_KILL_OTHER, 1001,
                       OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_WINDOW_CONTROL_OTHER, 1001,
                       OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_SCREENSHOT_OTHER, 1001,
                       OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_AUDIT_READ, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_GUEST_START, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_USER_SET_PIN_SELF, 1000,
                       OA_POLICY_ALLOW));
    CHECK(expect_check(&admin, OA_ACT_USER_SET_PIN_SELF, 1001,
                       OA_POLICY_DENY));

    CHECK(expect_check(&std, OA_ACT_USER_ADMIN, 0, OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_APP_INSTALL, 0, OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_SYSTEM_SETTINGS, 0, OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_TASK_KILL_OTHER, 1000,
                       OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_WINDOW_CONTROL_OTHER, 1000,
                       OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_SCREENSHOT_OTHER, 1000,
                       OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_AUDIT_READ, 0, OA_POLICY_DENY));
    CHECK(expect_check(&std, OA_ACT_GUEST_START, 0, OA_POLICY_ALLOW));
    CHECK(expect_check(&std, OA_ACT_USER_SET_PIN_SELF, 1001,
                       OA_POLICY_ALLOW));
    CHECK(expect_check(&std, OA_ACT_USER_SET_PIN_SELF, 1000,
                       OA_POLICY_DENY));

    CHECK(expect_check(&guest, OA_ACT_APP_INSTALL, 0, OA_POLICY_DENY));
    CHECK(expect_check(&guest, OA_ACT_USER_SET_PIN_SELF, OA_UID_GUEST,
                       OA_POLICY_DENY));
    CHECK(expect_check(&guest, OA_ACT_GUEST_START, 0, OA_POLICY_DENY));

    /* File actions are DAC/VFS concerns; policy alone fails closed. */
    CHECK(expect_check(&std, OA_ACT_FILE_READ, 1001, OA_POLICY_DENY));
    CHECK(expect_check(&root, OA_ACT_FILE_READ, 1001, OA_POLICY_DENY));
    CHECK(expect_check(&admin, (uint32_t)OA_ACT_MAX, 0, OA_POLICY_DENY));

    oa_principal_t bad_role = make_actor(1002, 99);
    CHECK(expect_check(&bad_role, OA_ACT_APP_INSTALL, 0, OA_POLICY_DENY));

    CHECK(strcmp(policy_action_name(OA_ACT_USER_ADMIN), "user_admin") == 0);
    CHECK(strcmp(policy_action_name(OA_ACT_MAX), "unknown") == 0);
    CHECK(strcmp(policy_role_name(OA_ROLE_ADMIN), "admin") == 0);
    CHECK(strcmp(policy_role_name(99), "unknown") == 0);
}

static void test_authz_backends(void) {
    /* A backend can allow an action RBAC does not handle. */
    CHECK(policy_init(0) == OA_AUTH_OK);
    oa_authz_backend_ops_t allow = {.id = "allow100",
                                    .check = custom_allow_100};
    CHECK(authz_register_backend(&allow) == OA_AUTH_OK);
    CHECK(authz_register_backend(&allow) == OA_AUTH_EBUSY);
    CHECK(authz_register_backend(0) == OA_AUTH_EINVAL);
    oa_authz_result_t result = OA_AUTHZ_ABSTAIN;
    char reason[64];
    oa_authz_request_t req;
    memset(&req, 0, sizeof(req));
    req.subject_uid = 1001;
    req.subject_role = OA_ROLE_STANDARD;
    req.action = 100;
    req.resource_type = OA_AUTHZ_RES_ACTION;
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_ALLOW);
    req.action = 101;
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_DENY);
    CHECK(strcmp(reason, "no_applicable_allow") == 0);

    /* DENY from any backend wins over ALLOW. */
    CHECK(policy_init(0) == OA_AUTH_OK);
    oa_authz_backend_ops_t allow100 = {.id = "allow100",
                                       .check = custom_allow_100};
    oa_authz_backend_ops_t deny100 = {.id = "deny100",
                                      .check = custom_deny_100};
    CHECK(authz_register_backend(&allow100) == OA_AUTH_OK);
    CHECK(authz_register_backend(&deny100) == OA_AUTH_OK);
    req.action = 100;
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_DENY);
    CHECK(strcmp(reason, "custom_deny") == 0);

    /* A custom allow must not override built-in RBAC deny. */
    CHECK(policy_init(0) == OA_AUTH_OK);
    oa_authz_backend_ops_t allow_all = {.id = "allow_all",
                                        .check = custom_always};
    g_custom_result = OA_AUTHZ_ALLOW;
    CHECK(authz_register_backend(&allow_all) == OA_AUTH_OK);
    oa_principal_t std = make_actor(1001, OA_ROLE_STANDARD);
    CHECK(expect_check(&std, OA_ACT_APP_INSTALL, 0, OA_POLICY_DENY));
    oa_principal_t admin = make_actor(1000, OA_ROLE_ADMIN);
    CHECK(expect_check(&admin, OA_ACT_APP_INSTALL, 0, OA_POLICY_ALLOW));
    req.action = 200;
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_ALLOW);
    req.action = 201;
    g_custom_result = OA_AUTHZ_ABSTAIN;
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_DENY);

    /* Backend errors and invalid results fail closed. */
    CHECK(policy_init(0) == OA_AUTH_OK);
    oa_authz_backend_ops_t err = {.id = "err", .check = custom_error};
    CHECK(authz_register_backend(&err) == OA_AUTH_OK);
    req.action = 100;
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_DENY);
    CHECK(strcmp(reason, "backend_error") == 0);

    CHECK(policy_init(0) == OA_AUTH_OK);
    oa_authz_backend_ops_t bad = {.id = "bad", .check = custom_invalid};
    CHECK(authz_register_backend(&bad) == OA_AUTH_OK);
    CHECK(authz_check(&req, &result, reason, sizeof(reason)) == OA_AUTH_OK);
    CHECK(result == OA_AUTHZ_DENY);
    CHECK(strcmp(reason, "invalid_result") == 0);

    CHECK(authz_check(0, &result, reason, sizeof(reason)) ==
          OA_AUTH_EINVAL);
    CHECK(authz_check(&req, 0, reason, sizeof(reason)) == OA_AUTH_EINVAL);
    CHECK(g_custom_calls > 0);
}

int main(void) {
    test_builtin_rbac();
    test_authz_backends();
    if (failures) {
        printf("policy tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("policy tests: all passed\n");
    return 0;
}
