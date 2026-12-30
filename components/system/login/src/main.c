/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * EL0 login/session manager.  Authenticates through OA_EP_IDENTITY, launches
 * the user app with root-only rt_spawn_user(uid), tracks the single active
 * foreground session, supports lock/unlock/logout, kills the user's processes
 * by uid on logout, and emits audit events via OA_EP_AUDIT.
 */

#include "runtime.h"
#include "service_client.h"
#include "fs.h"
#include "oa_auth_types.h"
#include "oa_auth_wire.h"

#include <string.h>

typedef struct {
    int active;
    int locked;
    uint32_t session_id;
    uint32_t uid;
    uint32_t role;
    long child_pid;
    char app[16];
} login_state_t;

static login_state_t g_state;

static int identity_request(oa_ipc_msg_t *msg) {
    long rc = rt_ipc_call(OA_EP_IDENTITY, msg);
    if (rc < 0) {
        return (int)rc;
    }
    return (int)msg->code;
}

static void audit_event(uint32_t actor_uid, uint32_t actor_role,
                        uint32_t session_id, uint32_t target_uid,
                        uint16_t action, uint16_t result, uint16_t level,
                        const char *resource, const char *reason) {
    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_AUW_OP_EMIT;
    msg.words[0] = actor_uid;
    msg.words[1] = actor_role;
    msg.words[2] = session_id;
    msg.words[3] = target_uid;
    msg.words[4] = (unsigned long)level |
                   ((unsigned long)action << 16);
    msg.words[5] = result;
    oa_wire_put_text(msg.words, 6, 2, resource);
    oa_wire_put_text(msg.words, 8, 2, reason);
    (void)rt_ipc_call(OA_EP_AUDIT, &msg);
}

static int parse_task_line(const char *line, int *out_pid, int *out_uid) {
    const char *p = line;
    while (*p == ' ') {
        p++;
    }
    if (*p < '0' || *p > '9') {
        return 0;
    }
    long pid = 0;
    while (*p >= '0' && *p <= '9') {
        pid = pid * 10 + (*p - '0');
        p++;
    }
    /* Skip PPID NAME STATE CPU LEVEL MEM EXIT CPU% tokens; parse UID token. */
    for (int tok = 1; tok <= 9; tok++) {
        while (*p == ' ' || *p == '\t' || *p == '\r') {
            p++;
        }
        if (tok == 9) {
            if (*p < '0' || *p > '9') {
                return 0;
            }
            long uid = 0;
            while (*p >= '0' && *p <= '9') {
                uid = uid * 10 + (*p - '0');
                p++;
            }
            *out_pid = (int)pid;
            *out_uid = (int)uid;
            return 1;
        }
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' &&
               *p != '\n') {
            p++;
        }
    }
    return 0;
}

static void kill_uid_processes(int uid) {
    if (uid <= 0) {
        return;
    }
    char buf[2048];
    for (int pass = 0; pass < 8; pass++) {
        long n = rt_task_info(buf, sizeof(buf));
        if (n <= 0) {
            return;
        }
        int killed = 0;
        long i = 0;
        while (i < n) {
            long start = i;
            while (i < n && buf[i] != '\n') {
                i++;
            }
            long end = i;
            if (i < n) {
                i++;
            }
            if (end <= start) {
                continue;
            }
            char line[160];
            long len = end - start;
            if (len >= (long)sizeof(line)) {
                len = (long)sizeof(line) - 1;
            }
            memcpy(line, buf + start, (unsigned long)len);
            line[len] = 0;
            int pid = 0;
            int task_uid = -1;
            if (parse_task_line(line, &pid, &task_uid) &&
                task_uid == uid && pid > 0) {
                if (rt_kill(pid) == 0) {
                    killed++;
                }
            }
        }
        if (!killed) {
            return;
        }
        rt_sleep_ticks(1);
    }
}

static void write_active_user(const char *name) {
    if (!name || !name[0]) {
        return;
    }
    long fd = fs_open("/etc/active-user",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0) {
        (void)fs_mkdir("/etc");
        fd = fs_open("/etc/active-user",
                     FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    }
    if (fd < 0) {
        return;
    }
    unsigned long len = 0;
    while (name[len] && len < 31) {
        len++;
    }
    if (len > 0) {
        (void)fs_write((int)fd, name, (long)len);
    }
    (void)fs_write((int)fd, "\n", 1);
    (void)fs_close((int)fd);
    (void)fs_chown("/etc/active-user", 0, 0);
    (void)fs_chmod("/etc/active-user", 0644);
}

static int handle_login(oa_ipc_msg_t *msg) {
    char name[32];
    char pin[32];
    char app[16];
    oa_wire_get_text(msg->words, 0, 4, name, sizeof(name));
    oa_wire_get_text(msg->words, 4, 4, pin, sizeof(pin));
    oa_wire_get_text(msg->words, 8, 2, app, sizeof(app));
    if (!app[0] || !name[0] || !pin[0]) {
        return OA_AUTH_EINVAL;
    }
    if (g_state.active) {
        return OA_AUTH_EBUSY;
    }
    oa_ipc_msg_t im;
    memset(&im, 0, sizeof(im));
    im.label = OA_IDW_OP_AUTHENTICATE;
    oa_wire_put_text(im.words, 0, 4, name);
    oa_wire_put_text(im.words, 4, 4, pin);
    int rc = identity_request(&im);
    if (rc != 0) {
        audit_event(0, OA_ROLE_ADMIN, 0, 0, OA_AUTH_EVENT_LOGIN_FAIL,
                    OA_AUTH_RESULT_FAILED, OA_AUTH_LEVEL_SECURITY,
                    "login", "auth_failed");
        return rc;
    }
    uint32_t uid = (uint32_t)im.words[0];
    uint32_t role = (uint32_t)im.words[1];
    uint32_t sid = (uint32_t)im.words[2];
    write_active_user(name);
    long child = rt_spawn_user(app, (long)uid);
    if (child <= 0) {
        memset(&im, 0, sizeof(im));
        im.label = OA_IDW_OP_SESSION_LOGOUT;
        im.words[0] = sid;
        (void)identity_request(&im);
        audit_event(uid, role, sid, uid, OA_AUTH_EVENT_LOGIN_FAIL,
                    OA_AUTH_RESULT_FAILED, OA_AUTH_LEVEL_SECURITY,
                    "login", "spawn_failed");
        return child < 0 ? (int)child : OA_AUTH_EACCES;
    }
    g_state.active = 1;
    g_state.locked = 0;
    g_state.session_id = sid;
    g_state.uid = uid;
    g_state.role = role;
    g_state.child_pid = child;
    memset(g_state.app, 0, sizeof(g_state.app));
    for (unsigned long i = 0; i + 1 < sizeof(g_state.app) && app[i]; i++) {
        g_state.app[i] = app[i];
    }
    audit_event(uid, role, sid, uid, OA_AUTH_EVENT_LOGIN_OK,
                OA_AUTH_RESULT_OK, OA_AUTH_LEVEL_INFO, "session",
                "login_ok");
    msg->words[0] = sid;
    msg->words[1] = uid;
    msg->words[2] = role;
    msg->words[3] = (unsigned long)child;
    msg->words[4] = OA_LGW_STATE_ACTIVE;
    return 0;
}

static int handle_lock(oa_ipc_msg_t *msg) {
    uint32_t sid = (uint32_t)msg->words[0];
    if (!g_state.active || g_state.locked ||
        sid != g_state.session_id) {
        return OA_AUTH_EACCES;
    }
    if (msg->uid != 0 && msg->uid != g_state.uid) {
        return OA_AUTH_EPERM;
    }
    oa_ipc_msg_t im;
    memset(&im, 0, sizeof(im));
    im.label = OA_IDW_OP_SESSION_LOCK;
    im.words[0] = sid;
    int rc = identity_request(&im);
    if (rc != 0) {
        return rc;
    }
    g_state.locked = 1;
    audit_event(g_state.uid, g_state.role, sid, g_state.uid,
                OA_AUTH_EVENT_SESSION_LOCK, OA_AUTH_RESULT_OK,
                OA_AUTH_LEVEL_INFO, "session", "lock");
    return 0;
}

static int handle_unlock(oa_ipc_msg_t *msg) {
    uint32_t sid = (uint32_t)msg->words[0];
    if (!g_state.active || !g_state.locked ||
        sid != g_state.session_id) {
        return OA_AUTH_EACCES;
    }
    if (msg->uid != 0 && msg->uid != g_state.uid) {
        return OA_AUTH_EPERM;
    }
    char pin[16];
    oa_wire_get_text(msg->words, 1, 2, pin, sizeof(pin));
    oa_ipc_msg_t im;
    memset(&im, 0, sizeof(im));
    im.label = OA_IDW_OP_SESSION_UNLOCK;
    im.words[0] = sid;
    oa_wire_put_text(im.words, 1, 2, pin);
    int rc = identity_request(&im);
    if (rc != 0) {
        audit_event(g_state.uid, g_state.role, sid, g_state.uid,
                    OA_AUTH_EVENT_SESSION_UNLOCK, OA_AUTH_RESULT_FAILED,
                    OA_AUTH_LEVEL_SECURITY, "session", "unlock_failed");
        return rc;
    }
    g_state.locked = 0;
    g_state.uid = (uint32_t)im.words[0];
    g_state.role = (uint32_t)im.words[1];
    audit_event(g_state.uid, g_state.role, sid, g_state.uid,
                OA_AUTH_EVENT_SESSION_UNLOCK, OA_AUTH_RESULT_OK,
                OA_AUTH_LEVEL_INFO, "session", "unlock");
    msg->words[0] = g_state.uid;
    msg->words[1] = g_state.role;
    msg->words[2] = sid;
    return 0;
}

static int handle_logout(oa_ipc_msg_t *msg) {
    uint32_t sid = (uint32_t)msg->words[0];
    if (!g_state.active || sid != g_state.session_id) {
        return OA_AUTH_EACCES;
    }
    if (msg->uid != 0 && msg->uid != g_state.uid) {
        return OA_AUTH_EPERM;
    }
    uint32_t uid = g_state.uid;
    uint32_t role = g_state.role;
    kill_uid_processes((int)uid);
    oa_ipc_msg_t im;
    memset(&im, 0, sizeof(im));
    im.label = OA_IDW_OP_SESSION_LOGOUT;
    im.words[0] = sid;
    int rc = identity_request(&im);
    memset(&g_state, 0, sizeof(g_state));
    audit_event(uid, role, sid, 0, OA_AUTH_EVENT_SESSION_END,
                OA_AUTH_RESULT_OK, OA_AUTH_LEVEL_INFO, "session",
                "logout");
    msg->words[0] = OA_LGW_STATE_IDLE;
    return rc;
}

static int handle_switch(oa_ipc_msg_t *msg) {
    if (!g_state.active || !g_state.locked) {
        return OA_AUTH_EACCES;
    }
    if (msg->uid != 0 && msg->uid != (long)g_state.uid) {
        return OA_AUTH_EPERM;
    }
    char name[32];
    char pin[16];
    oa_wire_get_text(msg->words, 0, 4, name, sizeof(name));
    oa_wire_get_text(msg->words, 4, 2, pin, sizeof(pin));
    if (!name[0] || !pin[0]) {
        return OA_AUTH_EINVAL;
    }
    uint32_t old_uid = g_state.uid;
    uint32_t old_role = g_state.role;
    uint32_t old_sid = g_state.session_id;
    oa_ipc_msg_t im;
    memset(&im, 0, sizeof(im));
    im.label = OA_IDW_OP_SESSION_SWITCH;
    im.words[0] = old_sid;
    oa_wire_put_text(im.words, 1, 4, name);
    oa_wire_put_text(im.words, 5, 2, pin);
    int rc = identity_request(&im);
    if (rc != 0) {
        audit_event(old_uid, old_role, old_sid, 0,
                    OA_AUTH_EVENT_SESSION_SWITCH, OA_AUTH_RESULT_FAILED,
                    OA_AUTH_LEVEL_WARN, "session", "switch_failed");
        return rc;
    }
    uint32_t new_uid = (uint32_t)im.words[0];
    uint32_t new_role = (uint32_t)im.words[1];
    uint32_t new_sid = (uint32_t)im.words[2];
    if (new_uid == old_uid && new_sid == old_sid) {
        g_state.locked = 0;
        audit_event(new_uid, new_role, new_sid, new_uid,
                    OA_AUTH_EVENT_SESSION_SWITCH, OA_AUTH_RESULT_OK,
                    OA_AUTH_LEVEL_INFO, "session", "unlocked");
        msg->words[0] = new_sid;
        msg->words[1] = new_uid;
        msg->words[2] = new_role;
        msg->words[3] = (unsigned long)g_state.child_pid;
        msg->words[4] = OA_LGW_STATE_ACTIVE;
        return 0;
    }
    const char *target_app = g_state.app[0] ? g_state.app : "yui-shell";
    g_state.active = 1;
    g_state.locked = 0;
    g_state.session_id = new_sid;
    g_state.uid = new_uid;
    g_state.role = new_role;
    g_state.child_pid = 0;
    write_active_user(name);
    long child = rt_spawn_user(target_app, (long)new_uid);
    if (child <= 0) {
        memset(&im, 0, sizeof(im));
        im.label = OA_IDW_OP_SESSION_LOGOUT;
        im.words[0] = new_sid;
        (void)identity_request(&im);
        memset(&g_state, 0, sizeof(g_state));
        if (old_uid != 0) {
            kill_uid_processes((int)old_uid);
        }
        audit_event(old_uid, old_role, old_sid, new_uid,
                    OA_AUTH_EVENT_SESSION_SWITCH, OA_AUTH_RESULT_FAILED,
                    OA_AUTH_LEVEL_SECURITY, "session", "spawn_failed");
        return child < 0 ? (int)child : OA_AUTH_EACCES;
    }
    g_state.child_pid = child;
    if (old_uid != new_uid) {
        kill_uid_processes((int)old_uid);
    }
    audit_event(old_uid, old_role, old_sid, new_uid,
                OA_AUTH_EVENT_SESSION_SWITCH, OA_AUTH_RESULT_OK,
                OA_AUTH_LEVEL_INFO, "session", "switch_user");
    msg->words[0] = new_sid;
    msg->words[1] = new_uid;
    msg->words[2] = new_role;
    msg->words[3] = (unsigned long)child;
    msg->words[4] = OA_LGW_STATE_ACTIVE;
    return 0;
}

static int handle_status(oa_ipc_msg_t *msg) {
    if (msg->uid != 0 && (!g_state.active || msg->uid != g_state.uid)) {
        return OA_AUTH_EPERM;
    }
    if (!g_state.active) {
        msg->words[0] = OA_LGW_STATE_IDLE;
        msg->words[1] = 0;
        msg->words[2] = 0;
        msg->words[3] = 0;
        msg->words[4] = 0;
        return 0;
    }
    msg->words[0] = g_state.locked ? OA_LGW_STATE_LOCKED
                                   : OA_LGW_STATE_ACTIVE;
    msg->words[1] = g_state.uid;
    msg->words[2] = g_state.role;
    msg->words[3] = g_state.session_id;
    msg->words[4] = (unsigned long)g_state.child_pid;
    return 0;
}

static int handle_message(oa_ipc_msg_t *msg) {
    switch ((unsigned int)msg->label) {
    case OA_LGW_OP_LOGIN:
        if (msg->uid != 0) {
            return OA_AUTH_EPERM;
        }
        return handle_login(msg);
    case OA_LGW_OP_LOCK:
        return handle_lock(msg);
    case OA_LGW_OP_UNLOCK:
        return handle_unlock(msg);
    case OA_LGW_OP_LOGOUT:
        return handle_logout(msg);
    case OA_LGW_OP_STATUS:
        return handle_status(msg);
    case OA_LGW_OP_SWITCH:
        return handle_switch(msg);
    default:
        return OA_AUTH_EINVAL;
    }
}

int main(void) {
    memset(&g_state, 0, sizeof(g_state));
    if (oa_service_register_rights("login", 1, OA_EP_LOGIN,
                                   OA_AUTH_RIGHT_BASIC) < 0) {
        rt_exit(1);
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_LOGIN, &msg) < 0) {
            break;
        }
        msg.code = handle_message(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
