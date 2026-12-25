/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Identity core implementation: accounts, salted iterated SHA-256 PIN hashes,
 * runtime sessions and policy-gated account management.
 */

#include "identity.h"
#include "policy.h"
#include "sha256.h"

#include <string.h>

#define SHA256_DIGEST_BYTES OA_SHA256_DIGEST_BYTES

static const char g_hex_digits[] = "0123456789abcdef";

static void hex_encode(const unsigned char *bytes, unsigned long len,
                       char *out) {
    for (unsigned long i = 0; i < len; i++) {
        out[i * 2] = g_hex_digits[(bytes[i] >> 4) & 0xfu];
        out[i * 2 + 1] = g_hex_digits[bytes[i] & 0xfu];
    }
    out[len * 2] = 0;
}

static void pin_hash_compute(const char *pin, const char *salt_hex,
                             uint64_t iterations,
                             char out_hex[OA_IDENTITY_HASH_HEX + 1]) {
    unsigned char input[16 + OA_IDENTITY_PIN_MAX + 1];
    unsigned char digest[SHA256_DIGEST_BYTES];
    unsigned char round_input[SHA256_DIGEST_BYTES + 16];
    unsigned long salt_len = (unsigned long)strlen(salt_hex);
    if (salt_len > 16) {
        salt_len = 16;
    }
    unsigned long pin_len = (unsigned long)strlen(pin);
    if (pin_len > OA_IDENTITY_PIN_MAX) {
        pin_len = OA_IDENTITY_PIN_MAX;
    }
    if (iterations == 0) {
        iterations = OA_IDENTITY_PIN_ITERS_DEFAULT;
    }
    if (iterations > 100000u) {
        iterations = 100000u;
    }
    for (unsigned long i = 0; i < salt_len; i++) {
        input[i] = (unsigned char)salt_hex[i];
    }
    for (unsigned long i = 0; i < pin_len; i++) {
        input[salt_len + i] = (unsigned char)pin[i];
    }
    oa_sha256(input, salt_len + pin_len, digest);
    for (uint64_t round = 1; round < iterations; round++) {
        for (int i = 0; i < SHA256_DIGEST_BYTES; i++) {
            round_input[i] = digest[i];
        }
        for (unsigned long i = 0; i < salt_len; i++) {
            round_input[SHA256_DIGEST_BYTES + i] = (unsigned char)salt_hex[i];
        }
        oa_sha256(round_input, SHA256_DIGEST_BYTES + salt_len, digest);
    }
    hex_encode(digest, SHA256_DIGEST_BYTES, out_hex);
}

static int constant_time_equal(const char *a, const char *b,
                               unsigned long len) {
    unsigned char diff = 0;
    for (unsigned long i = 0; i < len; i++) {
        diff |= (unsigned char)(a[i] ^ b[i]);
    }
    return diff == 0;
}

/* ---------------------------------------------------------------------- */
/* Identity state                                                         */
/* ---------------------------------------------------------------------- */

static oa_user_t g_users[OA_IDENTITY_MAX_USERS];
static int g_user_count;
static uint32_t g_next_uid = OA_UID_USER_MIN;

typedef struct {
    int used;
    oa_session_t info;
} session_slot_t;

static session_slot_t g_sessions[OA_IDENTITY_MAX_SESSIONS];
static uint32_t g_next_session_id = 1;
static uint64_t g_logical_time;
static uint64_t g_salt_counter = 0x9e3779b97f4a7c15ULL;

static uint64_t (*g_clock_fn)(void *ctx);
static void *g_clock_ctx;

static oa_identity_storage_ops_t g_storage;
static int g_has_storage;
static void *g_storage_ctx;

static int find_user_index(uint32_t uid) {
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].uid == uid) {
            return i;
        }
    }
    return -1;
}

static int find_name_index(const char *name) {
    for (int i = 0; i < g_user_count; i++) {
        if (strcmp(g_users[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int find_session_index(uint32_t session_id) {
    for (int i = 0; i < OA_IDENTITY_MAX_SESSIONS; i++) {
        if (g_sessions[i].used && g_sessions[i].info.id == session_id) {
            return i;
        }
    }
    return -1;
}

static int find_session_slot(void) {
    for (int i = 0; i < OA_IDENTITY_MAX_SESSIONS; i++) {
        if (!g_sessions[i].used ||
            g_sessions[i].info.state == OA_SESSION_ENDED) {
            return i;
        }
    }
    return -1;
}

static int has_live_session(void) {
    for (int i = 0; i < OA_IDENTITY_MAX_SESSIONS; i++) {
        if (g_sessions[i].used &&
            g_sessions[i].info.state != OA_SESSION_ENDED) {
            return 1;
        }
    }
    return 0;
}

static uint64_t now_ms(void) {
    if (g_clock_fn) {
        return g_clock_fn(g_clock_ctx);
    }
    g_logical_time += 1000;
    return g_logical_time;
}

static uint32_t next_uid_value(void) {
    uint32_t next = g_next_uid;
    if (next < OA_UID_USER_MIN) {
        next = OA_UID_USER_MIN;
    }
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].uid >= next) {
            next = g_users[i].uid + 1;
        }
    }
    return next;
}

static void generate_salt(uint32_t uid, const char *name,
                          char out[OA_IDENTITY_SALT_HEX + 1]) {
    uint64_t x = g_salt_counter++ ^ ((uint64_t)uid << 32) ^
                 0x9e3779b97f4a7c15ULL;
    if (name) {
        for (unsigned long i = 0; name[i]; i++) {
            x ^= (unsigned char)name[i];
            x *= 1099511628211ULL;
        }
    }
    if (x == 0) {
        x = 0x243f6a8885a308d3ULL;
    }
    unsigned char bytes[8];
    for (int i = 0; i < 8; i++) {
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        uint64_t v = x * 2685821657736338717ULL;
        bytes[i] = (unsigned char)(v >> (i * 8));
    }
    hex_encode(bytes, 8, out);
}

static void fill_user_secret(oa_user_t *user, const char *pin) {
    generate_salt(user->uid, user->name, user->pin_salt);
    user->pin_iters = OA_IDENTITY_PIN_ITERS_DEFAULT;
    pin_hash_compute(pin, user->pin_salt, user->pin_iters, user->pin_hash);
}

static int verify_user_pin(const oa_user_t *user, const char *pin) {
    if (!user || !pin || !pin[0] ||
        strlen(pin) > OA_IDENTITY_PIN_MAX) {
        return 0;
    }
    char computed[OA_IDENTITY_HASH_HEX + 1];
    if (strlen(user->pin_salt) != OA_IDENTITY_SALT_HEX ||
        strlen(user->pin_hash) != OA_IDENTITY_HASH_HEX) {
        return 0;
    }
    pin_hash_compute(pin, user->pin_salt, user->pin_iters, computed);
    return constant_time_equal(computed, user->pin_hash,
                               OA_IDENTITY_HASH_HEX);
}

static int storage_save(void) {
    if (!g_has_storage || !g_storage.save) {
        return OA_AUTH_OK;
    }
    return g_storage.save(g_storage_ctx, g_users, g_user_count,
                          g_next_uid);
}

static int policy_allows(const oa_principal_t *actor, uint32_t action,
                         uint32_t target_uid) {
    oa_policy_decision_t decision = OA_POLICY_DENY;
    char reason[32];
    int rc = policy_check(actor, action, target_uid, 0, &decision, reason,
                          sizeof(reason));
    return rc == OA_AUTH_OK && decision == OA_POLICY_ALLOW;
}

static int create_user_record(uint32_t uid, const char *name,
                              const char *display, uint8_t role,
                              uint8_t auto_login, const char *avatar,
                              const char *pin) {
    if (g_user_count >= OA_IDENTITY_MAX_USERS) {
        return OA_AUTH_ENOSPC;
    }
    if (!name || !name[0] || strlen(name) >= OA_IDENTITY_NAME_MAX) {
        return OA_AUTH_EINVAL;
    }
    if (!oa_auth_uid_is_user(uid) || find_user_index(uid) >= 0 ||
        find_name_index(name) >= 0) {
        return OA_AUTH_EBUSY;
    }
    if (role != OA_ROLE_STANDARD && role != OA_ROLE_ADMIN) {
        return OA_AUTH_EINVAL;
    }
    if (!pin || !pin[0] || strlen(pin) > OA_IDENTITY_PIN_MAX) {
        return OA_AUTH_EINVAL;
    }
    int index = g_user_count;
    oa_user_t *user = &g_users[index];
    memset(user, 0, sizeof(*user));
    user->uid = uid;
    strncpy(user->name, name, sizeof(user->name) - 1);
    const char *display_text = (display && display[0]) ? display : name;
    strncpy(user->display, display_text, sizeof(user->display) - 1);
    user->role = role;
    user->auto_login = auto_login;
    user->disabled = 0;
    strncpy(user->avatar, avatar ? avatar : "", sizeof(user->avatar) - 1);
    fill_user_secret(user, pin);
    g_user_count++;
    if (g_next_uid <= uid) {
        g_next_uid = uid + 1;
    }
    return OA_AUTH_OK;
}

/* ---------------------------------------------------------------------- */
/* Public API: init and read-only queries                                 */
/* ---------------------------------------------------------------------- */

int identity_set_storage(const oa_identity_storage_ops_t *ops, void *ctx) {
    if (!ops) {
        g_has_storage = 0;
        g_storage_ctx = 0;
        memset(&g_storage, 0, sizeof(g_storage));
        return OA_AUTH_OK;
    }
    if (!ops->load || !ops->save) {
        return OA_AUTH_EINVAL;
    }
    g_storage = *ops;
    g_storage_ctx = ctx;
    g_has_storage = 1;
    return OA_AUTH_OK;
}

void identity_set_clock(uint64_t (*clock_ms)(void *ctx), void *ctx) {
    g_clock_fn = clock_ms;
    g_clock_ctx = ctx;
}

int identity_init(const char *store_path) {
    (void)store_path;
    memset(g_users, 0, sizeof(g_users));
    g_user_count = 0;
    g_next_uid = OA_UID_USER_MIN;
    memset(g_sessions, 0, sizeof(g_sessions));
    g_next_session_id = 1;
    g_logical_time = 0;
    g_salt_counter = 0x9e3779b97f4a7c15ULL;

    if (g_has_storage && g_storage.load) {
        oa_user_t loaded[OA_IDENTITY_MAX_USERS];
        uint32_t next = 0;
        int count = g_storage.load(g_storage_ctx, loaded,
                                   OA_IDENTITY_MAX_USERS, &next);
        if (count < 0) {
            return count;
        }
        if (count > 0) {
            if (count > OA_IDENTITY_MAX_USERS) {
                count = OA_IDENTITY_MAX_USERS;
            }
            for (int i = 0; i < count; i++) {
                g_users[i] = loaded[i];
            }
            g_user_count = count;
            g_next_uid = next;
            if (g_next_uid < OA_UID_USER_MIN) {
                g_next_uid = OA_UID_USER_MIN;
            }
            g_next_uid = next_uid_value();
            return OA_AUTH_OK;
        }
    }

    int rc = create_user_record(OA_UID_USER_MIN, "yui", "YUI User",
                                OA_ROLE_ADMIN, 1, "#89b4fa", "1234");
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    g_next_uid = OA_UID_USER_MIN + 1;
    return storage_save();
}

int identity_get_user(uint32_t uid, oa_user_t *out) {
    if (!out) {
        return OA_AUTH_EINVAL;
    }
    int index = find_user_index(uid);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    *out = g_users[index];
    return OA_AUTH_OK;
}

int identity_find_uid(const char *name, uint32_t *out_uid) {
    if (!name || !out_uid) {
        return OA_AUTH_EINVAL;
    }
    int index = find_name_index(name);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    *out_uid = g_users[index].uid;
    return OA_AUTH_OK;
}

int identity_list_users(oa_user_t *out, int max) {
    if (max < 0 || (max > 0 && !out)) {
        return OA_AUTH_EINVAL;
    }
    int count = g_user_count < max ? g_user_count : max;
    for (int i = 0; i < count; i++) {
        out[i] = g_users[i];
    }
    return count;
}

int identity_uid_home(uint32_t uid, char *buf, unsigned long cap) {
    if (!buf || cap == 0) {
        return OA_AUTH_EINVAL;
    }
    if (uid == OA_UID_GUEST) {
        const char *guest = "/users/guest";
        unsigned long len = (unsigned long)strlen(guest);
        if (len + 1 > cap) {
            buf[0] = 0;
            return OA_AUTH_ENOSPC;
        }
        memcpy(buf, guest, len + 1);
        return OA_AUTH_OK;
    }
    const char *prefix = "/users/";
    unsigned long pos = 0;
    for (unsigned long i = 0; prefix[i]; i++) {
        if (pos + 1 >= cap) {
            buf[0] = 0;
            return OA_AUTH_ENOSPC;
        }
        buf[pos++] = prefix[i];
    }
    char digits[12];
    int n = 0;
    uint32_t value = uid;
    if (value == 0) {
        digits[n++] = '0';
    }
    while (value > 0) {
        digits[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        if (pos + 1 >= cap) {
            buf[0] = 0;
            return OA_AUTH_ENOSPC;
        }
        buf[pos++] = digits[--n];
    }
    buf[pos] = 0;
    return OA_AUTH_OK;
}

uint32_t identity_next_uid(void) {
    g_next_uid = next_uid_value();
    return g_next_uid;
}

/* ---------------------------------------------------------------------- */
/* Sessions                                                               */
/* ---------------------------------------------------------------------- */

static int fill_session(int slot, uint32_t uid, uint8_t role, int guest,
                        uint8_t method, oa_principal_t *out_principal,
                        uint32_t *out_session_id) {
    if (slot < 0 || slot >= OA_IDENTITY_MAX_SESSIONS) {
        return OA_AUTH_ENOSPC;
    }
    uint32_t id = g_next_session_id++;
    if (id == 0) {
        id = g_next_session_id++;
    }
    session_slot_t *entry = &g_sessions[slot];
    memset(entry, 0, sizeof(*entry));
    entry->used = 1;
    entry->info.id = id;
    entry->info.uid = uid;
    entry->info.role = role;
    entry->info.state = OA_SESSION_ACTIVE;
    entry->info.guest = (uint8_t)(guest ? 1 : 0);
    entry->info.auth_method = method;
    entry->info.created_at = now_ms();
    entry->info.locked_at = 0;
    if (out_principal) {
        out_principal->uid = uid;
        out_principal->role = role;
        out_principal->session_id = id;
    }
    if (out_session_id) {
        *out_session_id = id;
    }
    return OA_AUTH_OK;
}

static int create_session_internal(uint32_t uid, uint8_t role, int guest,
                                   uint8_t method,
                                   oa_principal_t *out_principal,
                                   uint32_t *out_session_id) {
    if (has_live_session()) {
        return OA_AUTH_EBUSY;
    }
    int slot = find_session_slot();
    if (slot < 0) {
        return OA_AUTH_ENOSPC;
    }
    return fill_session(slot, uid, role, guest, method, out_principal,
                        out_session_id);
}

int identity_authenticate(const char *name, const char *pin,
                          oa_principal_t *out_principal,
                          uint32_t *out_session_id) {
    if (!name || !pin || !out_principal || !out_session_id) {
        return OA_AUTH_EINVAL;
    }
    int index = find_name_index(name);
    if (index < 0) {
        return OA_AUTH_EACCES;
    }
    oa_user_t *user = &g_users[index];
    if (user->disabled || !verify_user_pin(user, pin)) {
        return OA_AUTH_EACCES;
    }
    return create_session_internal(user->uid, user->role, 0, OA_AUTH_PIN,
                                   out_principal, out_session_id);
}

int identity_session_create(uint32_t uid, uint8_t method,
                            oa_principal_t *out_principal,
                            uint32_t *out_session_id) {
    if (!out_principal || !out_session_id) {
        return OA_AUTH_EINVAL;
    }
    if (uid == OA_UID_GUEST) {
        if (method != OA_AUTH_GUEST) {
            return OA_AUTH_EINVAL;
        }
        return create_session_internal(OA_UID_GUEST, OA_ROLE_GUEST, 1,
                                       method, out_principal,
                                       out_session_id);
    }
    int index = find_user_index(uid);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    oa_user_t *user = &g_users[index];
    if (user->disabled) {
        return OA_AUTH_EACCES;
    }
    if (user->role != OA_ROLE_STANDARD && user->role != OA_ROLE_ADMIN) {
        return OA_AUTH_EACCES;
    }
    if (method != OA_AUTH_PIN && method != OA_AUTH_AUTO) {
        return OA_AUTH_EINVAL;
    }
    return create_session_internal(user->uid, user->role, 0, method,
                                   out_principal, out_session_id);
}

int identity_session_lock(uint32_t session_id) {
    int index = find_session_index(session_id);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    oa_session_t *session = &g_sessions[index].info;
    if (session->state != OA_SESSION_ACTIVE) {
        return OA_AUTH_EACCES;
    }
    session->state = OA_SESSION_LOCKED;
    session->locked_at = now_ms();
    return OA_AUTH_OK;
}

int identity_session_unlock(uint32_t session_id, const char *pin,
                            oa_principal_t *out_principal) {
    if (!out_principal) {
        return OA_AUTH_EINVAL;
    }
    int index = find_session_index(session_id);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    oa_session_t *session = &g_sessions[index].info;
    if (session->state != OA_SESSION_LOCKED) {
        return OA_AUTH_EACCES;
    }
    if (session->guest) {
        if (pin && pin[0]) {
            return OA_AUTH_EACCES;
        }
    } else {
        int user_index = find_user_index(session->uid);
        if (user_index < 0 || g_users[user_index].disabled ||
            !verify_user_pin(&g_users[user_index], pin)) {
            return OA_AUTH_EACCES;
        }
    }
    session->state = OA_SESSION_ACTIVE;
    session->locked_at = 0;
    out_principal->uid = session->uid;
    out_principal->role = session->role;
    out_principal->session_id = session->id;
    return OA_AUTH_OK;
}

int identity_session_switch(uint32_t old_session_id, const char *name,
                            const char *pin,
                            oa_principal_t *out_principal) {
    if (!name || !pin || !out_principal) {
        return OA_AUTH_EINVAL;
    }
    int old_index = find_session_index(old_session_id);
    if (old_index < 0) {
        return OA_AUTH_ENOENT;
    }
    oa_session_t *old = &g_sessions[old_index].info;
    if (old->state != OA_SESSION_LOCKED) {
        return OA_AUTH_EACCES;
    }
    int user_index = find_name_index(name);
    if (user_index < 0) {
        return OA_AUTH_EACCES;
    }
    oa_user_t *user = &g_users[user_index];
    if (user->disabled || !verify_user_pin(user, pin)) {
        return OA_AUTH_EACCES;
    }
    if (user->uid == old->uid) {
        old->state = OA_SESSION_ACTIVE;
        old->locked_at = 0;
        out_principal->uid = old->uid;
        out_principal->role = old->role;
        out_principal->session_id = old->id;
        return OA_AUTH_OK;
    }
    int new_slot = -1;
    for (int i = 0; i < OA_IDENTITY_MAX_SESSIONS; i++) {
        if (i == old_index) {
            continue;
        }
        if (!g_sessions[i].used ||
            g_sessions[i].info.state == OA_SESSION_ENDED) {
            new_slot = i;
            break;
        }
    }
    if (new_slot < 0) {
        return OA_AUTH_ENOSPC;
    }
    old->state = OA_SESSION_ENDED;
    old->locked_at = 0;
    return fill_session(new_slot, user->uid, user->role, 0, OA_AUTH_PIN,
                        out_principal, 0);
}

int identity_session_logout(uint32_t session_id) {
    int index = find_session_index(session_id);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    g_sessions[index].info.state = OA_SESSION_ENDED;
    g_sessions[index].info.locked_at = 0;
    return OA_AUTH_OK;
}

int identity_session_get(uint32_t session_id, oa_session_t *out) {
    if (!out) {
        return OA_AUTH_EINVAL;
    }
    int index = find_session_index(session_id);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    *out = g_sessions[index].info;
    return OA_AUTH_OK;
}

int identity_principal_from_session(uint32_t session_id,
                                    oa_principal_t *out) {
    if (!out) {
        return OA_AUTH_EINVAL;
    }
    int index = find_session_index(session_id);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    oa_session_t *session = &g_sessions[index].info;
    if (session->state != OA_SESSION_ACTIVE) {
        return OA_AUTH_EACCES;
    }
    out->uid = session->uid;
    out->role = session->role;
    out->session_id = session->id;
    return OA_AUTH_OK;
}

/* ---------------------------------------------------------------------- */
/* Policy-gated account administration                                    */
/* ---------------------------------------------------------------------- */

static int count_active_admins(void) {
    int count = 0;
    for (int i = 0; i < g_user_count; i++) {
        if (g_users[i].role == OA_ROLE_ADMIN && !g_users[i].disabled) {
            count++;
        }
    }
    return count;
}

int identity_user_create(const oa_principal_t *actor,
                         const oa_user_t *user, const char *pin) {
    if (!actor || !user || !pin) {
        return OA_AUTH_EINVAL;
    }
    if (!policy_allows(actor, OA_ACT_USER_ADMIN, 0) ||
        actor->uid == OA_UID_GUEST) {
        return OA_AUTH_EPERM;
    }
    if (user->uid == OA_UID_ROOT ||
        !oa_auth_uid_is_user(user->uid)) {
        return OA_AUTH_EINVAL;
    }
    int rc = create_user_record(user->uid, user->name, user->display,
                                user->role, user->auto_login, user->avatar,
                                pin);
    if (rc != OA_AUTH_OK) {
        return rc;
    }
    rc = storage_save();
    if (rc < 0) {
        g_user_count--;
        return rc;
    }
    return OA_AUTH_OK;
}

int identity_user_update(const oa_principal_t *actor,
                         uint32_t uid, const oa_user_t *patch) {
    if (!actor || !patch) {
        return OA_AUTH_EINVAL;
    }
    if (!policy_allows(actor, OA_ACT_USER_ADMIN, 0) ||
        actor->uid == OA_UID_GUEST) {
        return OA_AUTH_EPERM;
    }
    int index = find_user_index(uid);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    if (patch->role != OA_ROLE_STANDARD &&
        patch->role != OA_ROLE_ADMIN) {
        return OA_AUTH_EINVAL;
    }
    const char *new_name = patch->name[0] ? patch->name
                                          : g_users[index].name;
    if (!new_name[0] || strlen(new_name) >= OA_IDENTITY_NAME_MAX) {
        return OA_AUTH_EINVAL;
    }
    int existing = find_name_index(new_name);
    if (existing >= 0 && existing != index) {
        return OA_AUTH_EBUSY;
    }

    oa_user_t updated = g_users[index];
    strncpy(updated.name, new_name, sizeof(updated.name) - 1);
    updated.name[sizeof(updated.name) - 1] = 0;
    if (patch->display[0]) {
        strncpy(updated.display, patch->display,
                sizeof(updated.display) - 1);
        updated.display[sizeof(updated.display) - 1] = 0;
    }
    if (patch->avatar[0]) {
        strncpy(updated.avatar, patch->avatar,
                sizeof(updated.avatar) - 1);
        updated.avatar[sizeof(updated.avatar) - 1] = 0;
    }
    updated.role = patch->role;
    updated.auto_login = patch->auto_login ? 1 : 0;
    updated.disabled = patch->disabled ? 1 : 0;

    int was_admin = g_users[index].role == OA_ROLE_ADMIN &&
                    !g_users[index].disabled;
    int now_admin = updated.role == OA_ROLE_ADMIN && !updated.disabled;
    if (was_admin && !now_admin && count_active_admins() <= 1) {
        return OA_AUTH_EBUSY;
    }
    g_users[index] = updated;
    int rc = storage_save();
    return rc < 0 ? rc : OA_AUTH_OK;
}

int identity_user_delete(const oa_principal_t *actor, uint32_t uid) {
    if (!actor) {
        return OA_AUTH_EINVAL;
    }
    if (!policy_allows(actor, OA_ACT_USER_ADMIN, 0) ||
        actor->uid == OA_UID_GUEST) {
        return OA_AUTH_EPERM;
    }
    int index = find_user_index(uid);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    if (g_users[index].role == OA_ROLE_ADMIN &&
        !g_users[index].disabled && count_active_admins() <= 1) {
        return OA_AUTH_EBUSY;
    }
    for (int i = index; i + 1 < g_user_count; i++) {
        g_users[i] = g_users[i + 1];
    }
    g_user_count--;
    memset(&g_users[g_user_count], 0, sizeof(g_users[0]));
    for (int i = 0; i < OA_IDENTITY_MAX_SESSIONS; i++) {
        if (g_sessions[i].used && g_sessions[i].info.uid == uid &&
            g_sessions[i].info.state != OA_SESSION_ENDED) {
            g_sessions[i].info.state = OA_SESSION_ENDED;
        }
    }
    int rc = storage_save();
    return rc < 0 ? rc : OA_AUTH_OK;
}

int identity_user_set_pin(const oa_principal_t *actor,
                          uint32_t uid, const char *new_pin) {
    if (!actor || !new_pin) {
        return OA_AUTH_EINVAL;
    }
    if (!new_pin[0] || strlen(new_pin) > OA_IDENTITY_PIN_MAX) {
        return OA_AUTH_EINVAL;
    }
    int index = find_user_index(uid);
    if (index < 0) {
        return OA_AUTH_ENOENT;
    }
    int allowed = 0;
    if (actor->uid == uid) {
        allowed = policy_allows(actor, OA_ACT_USER_SET_PIN_SELF, uid);
    } else {
        allowed = policy_allows(actor, OA_ACT_USER_ADMIN, uid);
    }
    if (!allowed) {
        return OA_AUTH_EPERM;
    }
    if (g_users[index].disabled) {
        return OA_AUTH_EACCES;
    }
    fill_user_secret(&g_users[index], new_pin);
    int rc = storage_save();
    return rc < 0 ? rc : OA_AUTH_OK;
}
