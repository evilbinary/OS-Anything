/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * identity-qemu EL0 launcher/selftest.  The kernel starts this embedded
 * "init" image first; it brings up service/console, then exercises the
 * identity, policy and audit core libraries and prints deterministic serial
 * output for QEMU verification.
 */

#include "mk.h"
#include "fs.h"
#include "service.h"
#include "identity.h"
#include "policy.h"
#include "audit.h"
#include "oa_auth_wire.h"

#include <string.h>

#define EV_LOGIN_OK 100
#define EV_LOGIN_FAIL 101
#define EV_SESSION_LOCK 102
#define EV_SESSION_UNLOCK 103
#define EV_SESSION_END 104
#define EV_ACCOUNT_CREATE 105
#define EV_PIN_CHANGE 106
#define EV_POLICY_DENY 107
#define EV_GUEST_START 108

static int g_failures;
static uint64_t g_clock_ms = 1000;

static void out(const char *text) {
    mk_console_puts(text);
}

static void result_line(const char *name, int ok) {
    out("[identity-selftest] ");
    out(name);
    out(ok ? " ok=1\n" : " ok=0\n");
    if (!ok) {
        g_failures++;
    }
}

static uint64_t selftest_clock(void *ctx) {
    (void)ctx;
    g_clock_ms += 1000;
    return g_clock_ms;
}

static void audit_sink(void *ctx, const oa_audit_event_t *event) {
    (void)ctx;
    char line[320];
    if (audit_format_json(event, line, sizeof(line)) <= 0) {
        return;
    }
    out("[identity-audit] ");
    out(line);
    out("\n");
}

static void emit_event(uint32_t actor_uid, uint32_t actor_role,
                       uint32_t session_id, uint32_t target_uid,
                       uint16_t action, uint16_t result, uint16_t level,
                       const char *resource, const char *reason) {
    oa_audit_event_t event;
    memset(&event, 0, sizeof(event));
    event.actor_uid = actor_uid;
    event.actor_role = actor_role;
    event.session_id = session_id;
    event.target_uid = target_uid;
    event.action = action;
    event.result = result;
    event.level = level;
    if (resource) {
        strncpy(event.resource, resource, sizeof(event.resource) - 1);
    }
    if (reason) {
        strncpy(event.reason, reason, sizeof(event.reason) - 1);
    }
    (void)audit_emit(&event);
}

static int wait_service(const char *name) {
    for (int i = 0; i < 2000; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        mk_sleep_ticks(1);
    }
    return -1;
}

static int text_contains(const char *text, const char *needle) {
    if (!text || !needle || !needle[0]) {
        return 0;
    }
    for (const char *p = text; *p; p++) {
        const char *a = p;
        const char *b = needle;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) {
            return 1;
        }
    }
    return 0;
}

static int service_call(int ep, mk_msg_t *msg) {
    long rc = mk_ipc_call(ep, msg);
    if (rc < 0) {
        return (int)rc;
    }
    return (int)msg->code;
}

static void service_put_auth(mk_msg_t *msg, unsigned int label,
                             const char *name, const char *pin) {
    memset(msg, 0, sizeof(*msg));
    msg->label = label;
    oa_wire_put_text(msg->words, 0, 4, name);
    oa_wire_put_text(msg->words, 4, 4, pin);
}

static int test_services(void) {
    mk_msg_t m;
    service_put_auth(&m, OA_IDW_OP_AUTHENTICATE, "yui", "1234");
    int rc = service_call(MK_EP_IDENTITY, &m);
    if (rc != 0 || m.words[0] != 1000 ||
        m.words[1] != OA_ROLE_ADMIN || m.words[2] == 0) {
        return 0;
    }
    uint32_t admin_sid = (uint32_t)m.words[2];

    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_GET;
    m.words[0] = admin_sid;
    rc = service_call(MK_EP_IDENTITY, &m);
    if (rc != 0 || m.words[0] != OA_SESSION_ACTIVE ||
        m.words[1] != 1000 || m.words[2] != OA_ROLE_ADMIN) {
        return 0;
    }

    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_USER_CREATE;
    m.words[0] = admin_sid;
    m.words[1] = 1001;
    m.words[2] = OA_ROLE_STANDARD;
    oa_wire_put_text(m.words, 3, 2, "svcuser");
    oa_wire_put_text(m.words, 5, 2, "2468");
    if (service_call(MK_EP_IDENTITY, &m) != 0) {
        return 0;
    }

    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_LOGOUT;
    m.words[0] = admin_sid;
    if (service_call(MK_EP_IDENTITY, &m) != 0) {
        return 0;
    }

    service_put_auth(&m, OA_IDW_OP_AUTHENTICATE, "svcuser", "2468");
    rc = service_call(MK_EP_IDENTITY, &m);
    if (rc != 0 || m.words[0] != 1001 ||
        m.words[1] != OA_ROLE_STANDARD || m.words[2] == 0) {
        return 0;
    }
    uint32_t user_sid = (uint32_t)m.words[2];

    /* Standard session cannot create accounts through identity service. */
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_USER_CREATE;
    m.words[0] = user_sid;
    m.words[1] = 1003;
    m.words[2] = OA_ROLE_ADMIN;
    oa_wire_put_text(m.words, 3, 2, "bad");
    oa_wire_put_text(m.words, 5, 2, "1234");
    if (service_call(MK_EP_IDENTITY, &m) >= 0) {
        return 0;
    }

    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_LOCK;
    m.words[0] = user_sid;
    if (service_call(MK_EP_IDENTITY, &m) != 0) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_GET;
    m.words[0] = user_sid;
    if (service_call(MK_EP_IDENTITY, &m) != 0 ||
        m.words[0] != OA_SESSION_LOCKED) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_UNLOCK;
    m.words[0] = user_sid;
    oa_wire_put_text(m.words, 1, 2, "0000");
    if (service_call(MK_EP_IDENTITY, &m) >= 0) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_UNLOCK;
    m.words[0] = user_sid;
    oa_wire_put_text(m.words, 1, 2, "2468");
    if (service_call(MK_EP_IDENTITY, &m) != 0 ||
        m.words[0] != 1001 || m.words[2] != user_sid) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_LOGOUT;
    m.words[0] = user_sid;
    if (service_call(MK_EP_IDENTITY, &m) != 0) {
        return 0;
    }

    /* Storage roundtrip: identity service reloads users.json from VFS and
     * authenticates the persisted standard account. */
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_RELOAD;
    if (service_call(MK_EP_IDENTITY, &m) != 0) {
        return 0;
    }
    service_put_auth(&m, OA_IDW_OP_AUTHENTICATE, "svcuser", "2468");
    rc = service_call(MK_EP_IDENTITY, &m);
    if (rc != 0 || m.words[0] != 1001 ||
        m.words[1] != OA_ROLE_STANDARD) {
        return 0;
    }
    user_sid = (uint32_t)m.words[2];
    memset(&m, 0, sizeof(m));
    m.label = OA_IDW_OP_SESSION_LOGOUT;
    m.words[0] = user_sid;
    if (service_call(MK_EP_IDENTITY, &m) != 0) {
        return 0;
    }

    /* Policy service: standard denied, admin allowed. */
    memset(&m, 0, sizeof(m));
    m.label = OA_PLW_OP_CHECK;
    m.words[1] = OA_ACT_APP_INSTALL;
    m.words[3] = 1001;
    m.words[4] = OA_ROLE_STANDARD;
    rc = service_call(MK_EP_POLICY, &m);
    if (rc != 0 || m.words[0] != OA_POLICY_DENY) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_PLW_OP_CHECK;
    m.words[1] = OA_ACT_APP_INSTALL;
    m.words[3] = 1000;
    m.words[4] = OA_ROLE_ADMIN;
    rc = service_call(MK_EP_POLICY, &m);
    if (rc != 0 || m.words[0] != OA_POLICY_ALLOW) {
        return 0;
    }

    /* Audit service: emit one event, count and inspect it. */
    memset(&m, 0, sizeof(m));
    m.label = OA_AUW_OP_EMIT;
    m.words[0] = 1001;
    m.words[1] = OA_ROLE_STANDARD;
    m.words[4] = (unsigned long)OA_AUDIT_SECURITY |
                 ((unsigned long)OA_ACT_APP_INSTALL << 16);
    m.words[5] = OA_AUDIT_RESULT_DENIED;
    oa_wire_put_text(m.words, 6, 2, "/apps");
    oa_wire_put_text(m.words, 8, 2, "svc_policy");
    if (service_call(MK_EP_AUDIT, &m) != 0) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_AUW_OP_COUNT;
    if (service_call(MK_EP_AUDIT, &m) != 0 || m.words[0] != 1) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_AUW_OP_LAST;
    if (service_call(MK_EP_AUDIT, &m) != 0 || m.words[0] != 1 ||
        m.words[1] != 1) {
        return 0;
    }
    unsigned long ar = m.words[2];
    if ((ar & 0xffffUL) != OA_ACT_APP_INSTALL ||
        ((ar >> 16) & 0xffffUL) != OA_AUDIT_RESULT_DENIED ||
        m.words[3] != OA_AUDIT_SECURITY || m.words[4] != 1001 ||
        m.words[6] != 0) {
        return 0;
    }

    /* Service-manager cap lookup uses registered rights + caller uid. */
    service_cap_handle_t handle;
    memset(&handle, 0, sizeof(handle));
    if (oa_service_cap_request("identity", 1, OA_AUTH_RIGHT_BASIC,
                               &handle) != 0 ||
        handle.cap == 0 || handle.endpoint != MK_EP_IDENTITY ||
        (handle.rights & OA_AUTH_RIGHT_BASIC) == 0) {
        return 0;
    }
    memset(&handle, 0, sizeof(handle));
    if (oa_service_cap_request("identity", 1, OA_AUTH_RIGHT_ADMIN,
                               &handle) != 0 ||
        handle.cap == 0) {
        return 0;
    }
    memset(&handle, 0, sizeof(handle));
    if (oa_service_cap_request("policy", 1, OA_AUTH_RIGHT_BASIC,
                               &handle) != 0 ||
        handle.cap == 0 || handle.endpoint != MK_EP_POLICY) {
        return 0;
    }
    memset(&handle, 0, sizeof(handle));
    if (oa_service_cap_request("audit", 1, OA_AUTH_RIGHT_BASIC,
                               &handle) != 0 ||
        handle.cap == 0 || handle.endpoint != MK_EP_AUDIT) {
        return 0;
    }
    return 1;
}

static int test_storage_file(void) {
    char buf[1025];
    long fd = fs_open("/system/users.json", FS_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    long n = fs_read((int)fd, buf, sizeof(buf) - 1);
    (void)fs_close((int)fd);
    if (n <= 0) {
        return 0;
    }
    buf[n] = 0;
    if (!text_contains(buf, "\"version\":1") ||
        !text_contains(buf, "\"svcuser\"") ||
        !text_contains(buf, "\"pin_hash\"") ||
        text_contains(buf, "2468")) {
        return 0;
    }
    fs_stat_t st;
    if (fs_stat("/system/users.json", &st) != 0 || st.uid != 0 ||
        (st.mode & 0777U) != 0600U) {
        return 0;
    }
    return 1;
}

static int test_home(void) {
    fs_stat_t st;
    if (fs_stat("/users/svcuser", &st) != 0 ||
        st.type != FS_TYPE_DIR || st.uid != 1001 ||
        (st.mode & 0777U) != 0700U) {
        return 0;
    }
    if (fs_stat("/users/svcuser/Files", &st) != 0 ||
        st.type != FS_TYPE_DIR || st.uid != 1001 ||
        (st.mode & 0777U) != 0700U) {
        return 0;
    }
    if (fs_stat("/users/svcuser/config.json", &st) != 0 ||
        st.uid != 1001 || (st.mode & 0777U) != 0600U) {
        return 0;
    }
    return 1;
}

static int test_login_manager(void) {
    mk_msg_t m;
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_LOGIN;
    oa_wire_put_text(m.words, 0, 4, "svcuser");
    oa_wire_put_text(m.words, 4, 4, "2468");
    oa_wire_put_text(m.words, 8, 2, "userprobe");
    int rc = service_call(MK_EP_LOGIN, &m);
    if (rc != 0 || m.words[0] == 0 || m.words[1] != 1001 ||
        m.words[2] != OA_ROLE_STANDARD || m.words[3] == 0) {
        return 0;
    }
    uint32_t sid = (uint32_t)m.words[0];
    mk_sleep_ticks(50);

    /* Only one foreground session may be active. */
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_LOGIN;
    oa_wire_put_text(m.words, 0, 4, "yui");
    oa_wire_put_text(m.words, 4, 4, "1234");
    oa_wire_put_text(m.words, 8, 2, "userprobe");
    if (service_call(MK_EP_LOGIN, &m) >= 0) {
        return 0;
    }

    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_STATUS;
    rc = service_call(MK_EP_LOGIN, &m);
    if (rc != 0 || m.words[0] != OA_LGW_STATE_ACTIVE ||
        m.words[1] != 1001 || m.words[3] != sid) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_LOCK;
    m.words[0] = sid;
    if (service_call(MK_EP_LOGIN, &m) != 0) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_STATUS;
    rc = service_call(MK_EP_LOGIN, &m);
    if (rc != 0 || m.words[0] != OA_LGW_STATE_LOCKED) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_UNLOCK;
    m.words[0] = sid;
    oa_wire_put_text(m.words, 1, 2, "0000");
    if (service_call(MK_EP_LOGIN, &m) >= 0) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_UNLOCK;
    m.words[0] = sid;
    oa_wire_put_text(m.words, 1, 2, "2468");
    rc = service_call(MK_EP_LOGIN, &m);
    if (rc != 0 || m.words[0] != 1001 || m.words[2] != sid) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_LOGOUT;
    m.words[0] = sid;
    if (service_call(MK_EP_LOGIN, &m) != 0) {
        return 0;
    }
    memset(&m, 0, sizeof(m));
    m.label = OA_LGW_OP_STATUS;
    rc = service_call(MK_EP_LOGIN, &m);
    if (rc != 0 || m.words[0] != OA_LGW_STATE_IDLE) {
        return 0;
    }
    return 1;
}

static oa_principal_t empty_principal(void) {
    oa_principal_t principal;
    memset(&principal, 0, sizeof(principal));
    return principal;
}

int main(void) {
    if (mk_spawn("service") <= 0) {
        out("[identity-selftest] service spawn failed\n");
        mk_exit(1);
    }
    if (mk_spawn("console") <= 0) {
        out("[identity-selftest] console spawn failed\n");
        mk_exit(1);
    }
    if (wait_service("console") < 0) {
        out("[identity-selftest] console wait failed\n");
        mk_exit(1);
    }
    if (mk_spawn("vfs") <= 0 || wait_service("vfs") < 0) {
        out("[identity-selftest] vfs start failed\n");
        mk_exit(1);
    }
    if (mk_spawn("identity") <= 0 || mk_spawn("policy") <= 0 ||
        mk_spawn("audit") <= 0 || mk_spawn("login") <= 0 ||
        wait_service("identity") < 0 || wait_service("policy") < 0 ||
        wait_service("audit") < 0 || wait_service("login") < 0) {
        out("[identity-selftest] auth services spawn failed\n");
        mk_exit(1);
    }
    out("[identity-selftest] start\n");

    int ok_policy = policy_init(0) == OA_AUTH_OK;
    identity_set_clock(selftest_clock, 0);
    int ok_identity = identity_init(0) == OA_AUTH_OK;
    int ok_audit = audit_init(0) == OA_AUTH_OK;
    audit_set_clock(selftest_clock, 0);
    audit_set_sink(audit_sink, 0);
    result_line("init", ok_policy && ok_identity && ok_audit);

    oa_user_t admin_user;
    int default_ok = identity_get_user(1000, &admin_user) == OA_AUTH_OK &&
                     strcmp(admin_user.name, "yui") == 0 &&
                     admin_user.role == OA_ROLE_ADMIN &&
                     strlen(admin_user.pin_hash) == OA_IDENTITY_HASH_HEX &&
                     strcmp(admin_user.pin_hash, "1234") != 0 &&
                     admin_user.pin_iters == OA_IDENTITY_PIN_ITERS_DEFAULT;
    char home[32];
    default_ok = default_ok &&
                 identity_uid_home(1000, home, sizeof(home)) == OA_AUTH_OK &&
                 strcmp(home, "/users/yui") == 0;
    result_line("default-admin", default_ok);

    oa_principal_t principal = empty_principal();
    uint32_t sid = 0;
    int fail_ok = identity_authenticate("yui", "0000", &principal, &sid) ==
                  OA_AUTH_EACCES;
    if (fail_ok) {
        emit_event(1000, OA_ROLE_ADMIN, 0, 1000, EV_LOGIN_FAIL,
                   OA_AUDIT_RESULT_FAILED, OA_AUDIT_SECURITY,
                   "login:yui", "wrong_pin");
    }
    result_line("login-fail", fail_ok);

    int admin_ok = identity_authenticate("yui", "1234", &principal, &sid) ==
                       OA_AUTH_OK &&
                   principal.uid == 1000 &&
                   principal.role == OA_ROLE_ADMIN && sid > 0;
    if (admin_ok) {
        emit_event(principal.uid, principal.role, principal.session_id,
                   1000, EV_LOGIN_OK, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "login:yui", "pin_ok");
    }
    result_line("admin-login", admin_ok);

    oa_principal_t admin = principal;
    uint32_t admin_sid = sid;
    oa_user_t alice;
    memset(&alice, 0, sizeof(alice));
    alice.uid = 1001;
    strncpy(alice.name, "alice", sizeof(alice.name) - 1);
    strncpy(alice.display, "Alice", sizeof(alice.display) - 1);
    alice.role = OA_ROLE_STANDARD;
    int create_ok = identity_user_create(&admin, &alice, "4321") ==
                    OA_AUTH_OK;
    if (create_ok) {
        emit_event(admin.uid, admin.role, admin.session_id, 1001,
                   EV_ACCOUNT_CREATE, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "user:1001", "created");
    }
    result_line("create-user", create_ok);

    oa_policy_decision_t decision = OA_POLICY_DENY;
    char reason[32];
    int admin_policy = policy_check(&admin, OA_ACT_USER_ADMIN, 0, 0,
                                    &decision, reason, sizeof(reason)) ==
                           OA_AUTH_OK &&
                       decision == OA_POLICY_ALLOW;
    result_line("admin-policy", admin_policy);

    if (admin_ok) {
        identity_session_logout(admin_sid);
        emit_event(admin.uid, admin.role, admin_sid, 0, EV_SESSION_END,
                   OA_AUDIT_RESULT_OK, OA_AUDIT_INFO, "session", "logout");
    }

    principal = empty_principal();
    sid = 0;
    int alice_ok = identity_authenticate("alice", "4321", &principal, &sid) ==
                       OA_AUTH_OK &&
                   principal.uid == 1001 &&
                   principal.role == OA_ROLE_STANDARD;
    if (alice_ok) {
        emit_event(principal.uid, principal.role, principal.session_id,
                   1001, EV_LOGIN_OK, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "login:alice", "pin_ok");
    }
    result_line("alice-login", alice_ok);
    oa_principal_t alice_principal = principal;

    decision = OA_POLICY_DENY;
    int standard_deny = policy_check(&alice_principal,
                                     OA_ACT_APP_INSTALL, 0, 0,
                                     &decision, reason,
                                     sizeof(reason)) == OA_AUTH_OK &&
                        decision == OA_POLICY_DENY;
    int standard_admin_deny =
        identity_user_create(&alice_principal, &admin_user, "0000") ==
        OA_AUTH_EPERM;
    decision = OA_POLICY_DENY;
    int standard_self = policy_check(&alice_principal,
                                     OA_ACT_USER_SET_PIN_SELF, 1001, 0,
                                     &decision, reason,
                                     sizeof(reason)) == OA_AUTH_OK &&
                        decision == OA_POLICY_ALLOW;
    if (standard_deny) {
        emit_event(alice_principal.uid, alice_principal.role,
                   alice_principal.session_id, 0, OA_ACT_APP_INSTALL,
                   OA_AUDIT_RESULT_DENIED, OA_AUDIT_SECURITY, "/apps",
                   "policy_denied");
    }
    result_line("standard-denied",
                standard_deny && standard_admin_deny && standard_self);

    int pin_ok = identity_user_set_pin(&alice_principal, 1001, "9999") ==
                 OA_AUTH_OK;
    if (pin_ok) {
        emit_event(alice_principal.uid, alice_principal.role,
                   alice_principal.session_id, 1001, EV_PIN_CHANGE,
                   OA_AUDIT_RESULT_OK, OA_AUDIT_INFO, "user:1001",
                   "self_pin");
    }
    result_line("self-pin", pin_ok);
    if (alice_ok) {
        identity_session_logout(alice_principal.session_id);
        emit_event(alice_principal.uid, alice_principal.role,
                   alice_principal.session_id, 0, EV_SESSION_END,
                   OA_AUDIT_RESULT_OK, OA_AUDIT_INFO, "session", "logout");
    }

    oa_principal_t next_principal = empty_principal();
    uint32_t next_sid = 0;
    int old_pin_deny = identity_authenticate("alice", "4321",
                                             &next_principal,
                                             &next_sid) ==
                       OA_AUTH_EACCES;
    int new_pin_ok = identity_authenticate("alice", "9999",
                                           &next_principal,
                                           &next_sid) == OA_AUTH_OK;
    if (old_pin_deny) {
        emit_event(1001, OA_ROLE_STANDARD, 0, 1001, EV_LOGIN_FAIL,
                   OA_AUDIT_RESULT_FAILED, OA_AUDIT_SECURITY,
                   "login:alice", "old_pin");
    }
    if (new_pin_ok) {
        emit_event(next_principal.uid, next_principal.role,
                   next_principal.session_id, 1001, EV_LOGIN_OK,
                   OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "login:alice", "new_pin");
    }
    result_line("pin-change-relogin", old_pin_deny && new_pin_ok);
    alice_principal = next_principal;
    uint32_t alice_sid = next_sid;

    int lock_ok = identity_session_lock(alice_sid) == OA_AUTH_OK;
    oa_session_t session;
    int lock_state = identity_session_get(alice_sid, &session) ==
                         OA_AUTH_OK &&
                     session.state == OA_SESSION_LOCKED &&
                     session.locked_at > 0 &&
                     identity_principal_from_session(alice_sid,
                                                     &next_principal) ==
                         OA_AUTH_EACCES;
    int bad_unlock = identity_session_unlock(alice_sid, "0000",
                                             &next_principal) ==
                     OA_AUTH_EACCES;
    int good_unlock = identity_session_unlock(alice_sid, "9999",
                                              &next_principal) ==
                          OA_AUTH_OK &&
                      next_principal.uid == 1001 &&
                      next_principal.session_id == alice_sid;
    if (lock_ok) {
        emit_event(1001, OA_ROLE_STANDARD, alice_sid, 1001,
                   EV_SESSION_LOCK, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "session", "lock");
    }
    if (good_unlock) {
        emit_event(1001, OA_ROLE_STANDARD, alice_sid, 1001,
                   EV_SESSION_UNLOCK, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "session", "unlock");
    }
    result_line("lock-unlock",
                lock_ok && lock_state && bad_unlock && good_unlock);
    if (new_pin_ok) {
        identity_session_logout(alice_sid);
        emit_event(1001, OA_ROLE_STANDARD, alice_sid, 0, EV_SESSION_END,
                   OA_AUDIT_RESULT_OK, OA_AUDIT_INFO, "session", "logout");
    }

    oa_principal_t guest = empty_principal();
    uint32_t guest_sid = 0;
    int guest_ok = identity_session_create(OA_UID_GUEST, OA_AUTH_GUEST,
                                           &guest, &guest_sid) ==
                       OA_AUTH_OK &&
                   guest.uid == OA_UID_GUEST &&
                   guest.role == OA_ROLE_GUEST;
    char guest_home[32];
    guest_ok = guest_ok &&
               identity_uid_home(OA_UID_GUEST, guest_home,
                                 sizeof(guest_home)) == OA_AUTH_OK &&
               strcmp(guest_home, "/users/guest") == 0;
    guest_ok = guest_ok &&
               identity_session_lock(guest_sid) == OA_AUTH_OK &&
               identity_session_unlock(guest_sid, 0, &guest) == OA_AUTH_OK &&
               guest.uid == OA_UID_GUEST;
    if (guest_ok) {
        emit_event(guest.uid, guest.role, guest.session_id, guest.uid,
                   EV_GUEST_START, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "/users/guest", "guest");
    }
    result_line("guest", guest_ok);
    if (guest_ok) {
        identity_session_logout(guest_sid);
    }

    oa_principal_t audit_admin = empty_principal();
    audit_admin.uid = OA_UID_ROOT;
    audit_admin.role = OA_ROLE_ADMIN;
    oa_principal_t audit_standard = empty_principal();
    audit_standard.uid = 1001;
    audit_standard.role = OA_ROLE_STANDARD;
    oa_audit_event_t events[8];
    int q = audit_query(&audit_admin, 0, events, 8);
    int deny_q = audit_query(&audit_standard, 0, events, 8) ==
                 OA_AUTH_EPERM;
    oa_audit_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    filter.has_result = 1;
    filter.result = OA_AUDIT_RESULT_DENIED;
    int denied_q = audit_query(&audit_admin, &filter, events, 8);
    int audit_ok = q >= 4 && deny_q && denied_q >= 1;
    if (audit_ok) {
        char line[320];
        int n = audit_format_json(&events[0], line, sizeof(line));
        audit_ok = n > 0 && strstr(line, "\"action\":") != 0 &&
                   strstr(line, "\"reason\":") != 0;
    }
    result_line("audit", audit_ok);
    result_line("services", test_services());
    result_line("storage", test_storage_file());
    result_line("home", test_home());
    result_line("login-manager", test_login_manager());

    /* Kernel process uid + setuid/cap-drop probe in a forked child.  The child
     * reports through the exit code so it needs no console capability after
     * dropping to uid 1000. */
    int process_uid_ok = 0;
    if (mk_getuid() == 0 && mk_geteuid() == 0 && mk_getgid() == 0) {
        long pid = mk_fork();
        if (pid > 0) {
            int raw = -1;
            long waited = -11;
            for (int i = 0; i < 10000; i++) {
                waited = mk_wait_raw((int)pid, &raw, 0);
                if (waited != -11) {
                    break;
                }
                mk_yield();
            }
            process_uid_ok = waited == pid && raw == 0;
        } else if (pid == 0) {
            int fail = 0;
            if (mk_getuid() != 0 || mk_geteuid() != 0) {
                fail = 1;
            } else if (mk_cap_token(MK_CAP_OBJ_ENDPOINT, MK_EP_CONSOLE) <=
                       0) {
                fail = 2;
            } else if (mk_setuid(1000) != 0) {
                fail = 3;
            } else if (mk_getuid() != 1000 || mk_geteuid() != 1000) {
                fail = 4;
            } else if (mk_setuid(0) >= 0) {
                fail = 5;
            } else if (mk_cap_token(MK_CAP_OBJ_ENDPOINT, MK_EP_CONSOLE) >
                       0) {
                fail = 6;
            }
            mk_exit(fail);
        }
    }
    result_line("process-uid", process_uid_ok);

    /* Login/session manager proof: verify credentials, then ask the root
     * task factory to spawn a user image with uid=1001 and descriptor-granted
     * minimal caps. */
    oa_principal_t login_principal = empty_principal();
    uint32_t login_sid = 0;
    int login_spawn_ok = 0;
    if (identity_authenticate("alice", "9999", &login_principal,
                              &login_sid) == OA_AUTH_OK) {
        long spawned = mk_spawn_user("userprobe",
                                     (long)login_principal.uid);
        if (spawned > 0) {
            login_spawn_ok = 1;
            mk_sleep_ticks(50);
            emit_event(login_principal.uid, login_principal.role,
                       login_principal.session_id, login_principal.uid,
                       EV_LOGIN_OK, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                       "spawn:userprobe", "session_start");
        }
        identity_session_logout(login_sid);
        emit_event(login_principal.uid, login_principal.role, login_sid, 0,
                   EV_SESSION_END, OA_AUDIT_RESULT_OK, OA_AUDIT_INFO,
                   "session", "logout");
    }
    result_line("login-spawn", login_spawn_ok);
    result_line("done", g_failures == 0);

    if (g_failures) {
        mk_exit(1);
    }
    mk_exit(0);
    return 0;
}
