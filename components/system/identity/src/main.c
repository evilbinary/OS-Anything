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

#include "runtime.h"
#include "service_client.h"
#include "fs.h"
#include "identity.h"
#include "policy.h"
#include "oa_auth_wire.h"
#include "oa_config.h"

#include <string.h>

#define IDENTITY_STORE_DIR_DEFAULT "/etc"
#define IDENTITY_STORE_NAME "users.json"
#define IDENTITY_SEED_NAME "users.seed.json"
#define IDENTITY_STORE_MAX 1024

static char g_store_buf[IDENTITY_STORE_MAX];
static char g_store_dir[64] = IDENTITY_STORE_DIR_DEFAULT;
static char g_store_path[80] = "/etc/users.json";
static char g_seed_path[88] = "/etc/users.seed.json";

static void build_store_file_path(char *out, unsigned long cap,
                                  const char *dir, const char *name) {
    unsigned long pos = 0;
    for (unsigned long i = 0; dir[i] && pos + 1 < cap; i++) {
        out[pos++] = dir[i];
    }
    if (pos == 0 || out[pos - 1] != '/') {
        if (pos + 1 < cap) {
            out[pos++] = '/';
        }
    }
    for (unsigned long i = 0; name[i] && pos + 1 < cap; i++) {
        out[pos++] = name[i];
    }
    out[pos] = 0;
}

static void configure_store_path(void) {
    const char *dir = oa_instance_config_get("identity", "config.store_dir");
    if (!dir || !dir[0]) {
        dir = oa_instance_config_get("identity", "store_dir");
    }
    unsigned long len = dir ? (unsigned long)strlen(dir) : 0;
    if (!dir || dir[0] != '/' || len + 1 > sizeof(g_store_dir) ||
        strstr(dir, "..") != 0) {
        dir = IDENTITY_STORE_DIR_DEFAULT;
        len = (unsigned long)strlen(dir);
    }
    while (len > 1 && dir[len - 1] == '/') {
        len--;
    }
    for (unsigned long i = 0; i < len; i++) {
        g_store_dir[i] = dir[i];
    }
    g_store_dir[len] = 0;
    build_store_file_path(g_store_path, sizeof(g_store_path), g_store_dir,
                          IDENTITY_STORE_NAME);
    build_store_file_path(g_seed_path, sizeof(g_seed_path), g_store_dir,
                          IDENTITY_SEED_NAME);
}

static int identity_storage_save(void *ctx, const oa_user_t *users,
                                 int user_count, uint32_t next_uid);

static int identity_storage_load(void *ctx, oa_user_t *users,
                                 int max_users, uint32_t *next_uid) {
    (void)ctx;
    int from_seed = 0;
    long fd = fs_open(g_store_path, FS_O_RDONLY);
    if (fd < 0) {
        from_seed = 1;
        fd = fs_open(g_seed_path, FS_O_RDONLY);
    }
    if (fd < 0) {
        return 0; /* no file yet: identity_init creates default admin */
    }
    long n = fs_read((int)fd, g_store_buf, sizeof(g_store_buf) - 1);
    (void)fs_close((int)fd);
    if (n <= 0) {
        return 0;
    }
    int count = 0;
    uint32_t next = 0;
    int rc = identity_store_parse(g_store_buf, (unsigned long)n, users,
                                  max_users, &next, &count);
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    if (next_uid) {
        *next_uid = next;
    }
    if (from_seed) {
        rt_console_puts("[identity] users source=seed\n");
        if (count > 0) {
            (void)identity_storage_save(ctx, users, count, next);
        }
    } else {
        rt_console_puts("[identity] users source=runtime\n");
    }
    return count;
}

static int identity_storage_save(void *ctx, const oa_user_t *users,
                                 int user_count, uint32_t next_uid) {
    (void)ctx;
    unsigned long len = 0;
    int rc = identity_store_format(users, user_count, next_uid, g_store_buf,
                                   sizeof(g_store_buf), &len);
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    long fd = fs_open(g_store_path,
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd == FS_ENOENT) {
        (void)fs_mkdir(g_store_dir);
        fd = fs_open(g_store_path,
                     FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    }
    if (fd < 0) {
        return (int)fd;
    }
    long written = fs_write((int)fd, g_store_buf, len);
    (void)fs_chmod(g_store_path, 0600);
    (void)fs_close((int)fd);
    if (written != (long)len) {
        return written < 0 ? (int)written : OA_AUTH_ENOSPC;
    }
    return OA_AUTH_OK;
}

static const oa_identity_storage_ops_t g_storage_ops = {
    .load = identity_storage_load,
    .save = identity_storage_save,
};

static int path_append(char *buf, unsigned long cap, unsigned long *pos,
                       const char *text) {
    if (!buf || !text || !pos) {
        return OA_AUTH_EINVAL;
    }
    while (*text) {
        if (*pos + 1 >= cap) {
            buf[0] = 0;
            return OA_AUTH_ENOSPC;
        }
        buf[(*pos)++] = *text++;
    }
    buf[*pos] = 0;
    return OA_AUTH_OK;
}

static int home_path(char *out, unsigned long cap, const char *name,
                     const char *suffix) {
    if (!out || cap == 0 || !name || !name[0]) {
        return OA_AUTH_EINVAL;
    }
    out[0] = 0;
    unsigned long pos = 0;
    int rc = path_append(out, cap, &pos, "/users/");
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    rc = path_append(out, cap, &pos, name);
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    if (suffix && suffix[0]) {
        rc = path_append(out, cap, &pos, suffix);
    }
    return rc;
}

static int provision_home(uint32_t uid) {
    if (uid < OA_UID_USER_MIN || uid >= OA_UID_GUEST) {
        return OA_AUTH_EINVAL;
    }
    oa_user_t user;
    if (identity_get_user(uid, &user) != OA_AUTH_OK) {
        return OA_AUTH_ENOENT;
    }
    char home[64];
    char files[80];
    char config[80];
    if (home_path(home, sizeof(home), user.name, "") != OA_AUTH_OK ||
        home_path(files, sizeof(files), user.name, "/Files") != OA_AUTH_OK ||
        home_path(config, sizeof(config), user.name, "/config.json") !=
            OA_AUTH_OK) {
        return OA_AUTH_ENOSPC;
    }
    int rc = fs_mkdir(home);
    if (rc < 0) {
        return rc;
    }
    if (fs_chown(home, (int)uid, (int)uid) < 0 ||
        fs_chmod(home, 0700) < 0) {
        return OA_AUTH_EPERM;
    }
    rc = fs_mkdir(files);
    if (rc < 0) {
        return rc;
    }
    if (fs_chown(files, (int)uid, (int)uid) < 0 ||
        fs_chmod(files, 0700) < 0) {
        return OA_AUTH_EPERM;
    }
    fs_stat_t config_stat;
    long stat_rc = fs_stat(config, &config_stat);
    if (stat_rc == FS_ENOENT) {
        long fd = fs_open(config,
                          FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
        if (fd < 0) {
            return (int)fd;
        }
        static const char default_config[] = "{\"version\":1}\n";
        long n = fs_write((int)fd, default_config,
                          sizeof(default_config) - 1);
        (void)fs_close((int)fd);
        if (n != (long)(sizeof(default_config) - 1)) {
            return OA_AUTH_EACCES;
        }
    } else if (stat_rc != 0) {
        return (int)stat_rc;
    } else if (config_stat.type != FS_TYPE_FILE) {
        return OA_AUTH_EACCES;
    }
    if (fs_chown(config, (int)uid, (int)uid) < 0 ||
        fs_chmod(config, 0600) < 0) {
        return OA_AUTH_EPERM;
    }
    return OA_AUTH_OK;
}

static int session_owner_ok(const oa_ipc_msg_t *msg, uint32_t session_id,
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

static int active_actor(const oa_ipc_msg_t *msg, uint32_t session_id,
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

static int reply_principal(oa_ipc_msg_t *msg, const oa_principal_t *p) {
    msg->words[0] = p->uid;
    msg->words[1] = p->role;
    msg->words[2] = p->session_id;
    return 0;
}

static int hex_digit(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static unsigned long public_avatar_color(const oa_user_t *user, int ordinal) {
    static const unsigned long palette[] = {
        0x89b4faUL, 0xa6e3a1UL, 0xf9e2afUL,
        0xf38ba8UL, 0xcba6f7UL, 0x94e2d5UL,
    };
    if (user && user->avatar[0] == '#') {
        unsigned long rgb = 0;
        int ok = 1;
        for (int i = 1; i <= 6; i++) {
            int d = hex_digit(user->avatar[i]);
            if (d < 0) {
                ok = 0;
                break;
            }
            rgb = (rgb << 4) | (unsigned long)d;
        }
        if (ok) {
            return rgb & 0xffffffUL;
        }
    }
    return palette[ordinal % (int)(sizeof(palette) / sizeof(palette[0]))];
}

static unsigned long public_avatar_id(const oa_user_t *user) {
    static const char *const names[] = {
        "cat", "dog", "bird", "fox", "flower", "sunflower", "plant",
        "mountain", "forest", "beach", "lake", "desert", "autumn",
    };
    if (!user || !user->avatar[0]) {
        return OA_AVATAR_DEFAULT;
    }
    const char *base = user->avatar;
    for (const char *p = user->avatar; *p; p++) {
        if (*p == '/') {
            base = p + 1;
        }
    }
    char key[OA_IDENTITY_AVATAR_MAX];
    unsigned long len = 0;
    while (base[len] && len + 1 < sizeof(key)) {
        key[len] = base[len];
        len++;
    }
    key[len] = 0;
    if (len > 4 && strcmp(key + len - 4, ".png") == 0) {
        key[len - 4] = 0;
    }
    for (unsigned long i = 0;
         i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(key, names[i]) == 0) {
            return (unsigned long)(i + 1);
        }
    }
    return OA_AVATAR_DEFAULT;
}

static int handle_identity(oa_ipc_msg_t *msg) {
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
    case OA_IDW_OP_SESSION_SWITCH: {
        uint32_t sid = (uint32_t)msg->words[0];
        oa_session_t session;
        if (!session_owner_ok(msg, sid, &session)) {
            return OA_AUTH_EPERM;
        }
        char name[OA_IDENTITY_NAME_MAX];
        char pin[16];
        oa_wire_get_text(msg->words, 1, 4, name, sizeof(name));
        oa_wire_get_text(msg->words, 5, 2, pin, sizeof(pin));
        oa_principal_t principal;
        int rc = identity_session_switch(sid, name, pin, &principal);
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        return reply_principal(msg, &principal);
    }
    case OA_IDW_OP_USER_LIST: {
        uint32_t index = (uint32_t)msg->words[0];
        oa_user_t users[OA_IDENTITY_MAX_USERS];
        int total = identity_list_users(users, OA_IDENTITY_MAX_USERS);
        int count = 0;
        oa_user_t *selected = 0;
        int ordinal = 0;
        for (int i = 0; i < total; i++) {
            if (users[i].disabled) {
                continue;
            }
            if (count == (int)index) {
                selected = &users[i];
                ordinal = count;
            }
            count++;
        }
        if (!selected) {
            return OA_AUTH_ENOENT;
        }
        msg->words[0] = selected->uid;
        msg->words[1] = (unsigned long)selected->role |
                        (public_avatar_color(selected, ordinal) << 8) |
                        (public_avatar_id(selected) << 32);
        msg->words[2] = (unsigned long)count;
        oa_wire_put_text(msg->words, 3, 4, selected->name);
        oa_wire_put_text(msg->words, 7, 3, selected->display);
        return 0;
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
        int rc = identity_user_create(&actor, &user, pin);
        if (rc != OA_AUTH_OK) {
            return rc;
        }
        return provision_home(new_uid);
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
    case OA_IDW_OP_RELOAD:
        if (msg->uid != 0) {
            return OA_AUTH_EPERM;
        }
        return identity_init(0);
    default:
        return OA_AUTH_EINVAL;
    }
}

static void wait_vfs_ready(void) {
    for (int i = 0; i < 2000; i++) {
        int ep = 0;
        int version = 0;
        if (oa_service_lookup("vfs", 1, &ep, &version) == 0) {
            return;
        }
        rt_sleep_ticks(1);
    }
}

int main(void) {
    configure_store_path();
    wait_vfs_ready();
    if (policy_init(0) != OA_AUTH_OK ||
        identity_set_storage(&g_storage_ops, 0) != OA_AUTH_OK ||
        identity_init(0) != OA_AUTH_OK) {
        rt_exit(1);
    }
    if (oa_service_register_rights("identity", 1, OA_EP_IDENTITY,
                                   OA_AUTH_RIGHT_ALL) < 0) {
        rt_exit(1);
    }
    (void)fs_chmod("/users/Public", 0777);
    oa_user_t existing[OA_IDENTITY_MAX_USERS];
    int existing_count = identity_list_users(existing, OA_IDENTITY_MAX_USERS);
    for (int i = 0; i < existing_count; i++) {
        (void)provision_home(existing[i].uid);
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_IDENTITY, &msg) < 0) {
            break;
        }
        msg.code = handle_identity(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
