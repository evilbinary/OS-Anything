/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host tests for identity core: accounts, PIN hashing, sessions, policy-gated
 * administration and storage/clock adapters.
 */

#include <stdio.h>
#include <string.h>

#include "identity.h"
#include "policy.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static oa_principal_t actor_of(uint32_t uid, uint32_t role) {
    oa_principal_t actor;
    actor.uid = uid;
    actor.role = role;
    actor.session_id = 1;
    return actor;
}

static oa_user_t make_user(uint32_t uid, const char *name, uint8_t role) {
    oa_user_t user;
    memset(&user, 0, sizeof(user));
    user.uid = uid;
    snprintf(user.name, sizeof(user.name), "%s", name);
    snprintf(user.display, sizeof(user.display), "User %s", name);
    user.role = role;
    user.auto_login = 0;
    user.disabled = 0;
    snprintf(user.avatar, sizeof(user.avatar), "#f5e0dc");
    return user;
}

/* In-memory storage adapter for persistence tests. */
static oa_user_t g_saved_users[OA_IDENTITY_MAX_USERS];
static int g_saved_count;
static uint32_t g_saved_next;
static int g_save_calls;
static int g_load_calls;

static int mem_load(void *ctx, oa_user_t *users, int max_users,
                    uint32_t *next_uid) {
    (void)ctx;
    g_load_calls++;
    if (g_saved_count > max_users) {
        return -1;
    }
    for (int i = 0; i < g_saved_count; i++) {
        users[i] = g_saved_users[i];
    }
    *next_uid = g_saved_next;
    return g_saved_count;
}

static int mem_save(void *ctx, const oa_user_t *users, int user_count,
                    uint32_t next_uid) {
    (void)ctx;
    g_save_calls++;
    if (user_count < 0 || user_count > OA_IDENTITY_MAX_USERS) {
        return -1;
    }
    for (int i = 0; i < user_count; i++) {
        g_saved_users[i] = users[i];
    }
    g_saved_count = user_count;
    g_saved_next = next_uid;
    return 0;
}

static uint64_t fake_clock(void *ctx) {
    uint64_t *now = (uint64_t *)ctx;
    *now += 250;
    return *now;
}

static void reset_default(void) {
    CHECK(policy_init(0) == OA_AUTH_OK);
    CHECK(identity_set_storage(0, 0) == OA_AUTH_OK);
    identity_set_clock(0, 0);
    CHECK(identity_init(0) == OA_AUTH_OK);
}

static void test_default_and_sessions(void) {
    reset_default();

    oa_user_t user;
    CHECK(identity_get_user(1000, &user) == OA_AUTH_OK);
    CHECK(user.uid == 1000);
    CHECK(strcmp(user.name, "yui") == 0);
    CHECK(strcmp(user.display, "YUI User") == 0);
    CHECK(user.role == OA_ROLE_ADMIN);
    CHECK(user.auto_login == 1);
    CHECK(user.disabled == 0);
    CHECK(strlen(user.pin_salt) == OA_IDENTITY_SALT_HEX);
    CHECK(strlen(user.pin_hash) == OA_IDENTITY_HASH_HEX);
    CHECK(strstr(user.pin_hash, "1234") == 0);
    CHECK(user.pin_iters == OA_IDENTITY_PIN_ITERS_DEFAULT);

    char home[64];
    CHECK(identity_uid_home(1000, home, sizeof(home)) == OA_AUTH_OK);
    CHECK(strcmp(home, "/users/1000") == 0);
    CHECK(identity_uid_home(OA_UID_GUEST, home, sizeof(home)) ==
          OA_AUTH_OK);
    CHECK(strcmp(home, "/users/guest") == 0);
    char tiny[4];
    CHECK(identity_uid_home(1000, tiny, sizeof(tiny)) ==
          OA_AUTH_ENOSPC);
    CHECK(identity_uid_home(1000, 0, sizeof(home)) == OA_AUTH_EINVAL);
    CHECK(identity_uid_home(1000, home, 0) == OA_AUTH_EINVAL);

    uint32_t found = 0;
    CHECK(identity_find_uid("yui", &found) == OA_AUTH_OK);
    CHECK(found == 1000);
    CHECK(identity_find_uid("missing", &found) == OA_AUTH_ENOENT);
    CHECK(identity_next_uid() == 1001);
    CHECK(identity_get_user(1001, &user) == OA_AUTH_ENOENT);
    CHECK(identity_list_users(&user, 1) == 1);
    CHECK(identity_list_users(0, 0) == 0);
    CHECK(identity_list_users(0, 2) == OA_AUTH_EINVAL);

    oa_principal_t principal;
    uint32_t sid = 0;
    CHECK(identity_authenticate(0, "1234", &principal, &sid) ==
          OA_AUTH_EINVAL);
    CHECK(identity_authenticate("yui", 0, &principal, &sid) ==
          OA_AUTH_EINVAL);
    CHECK(identity_authenticate("yui", "1234", 0, &sid) ==
          OA_AUTH_EINVAL);
    CHECK(identity_authenticate("yui", "0000", &principal, &sid) ==
          OA_AUTH_EACCES);
    CHECK(identity_authenticate("nobody", "1234", &principal, &sid) ==
          OA_AUTH_EACCES);

    CHECK(identity_authenticate("yui", "1234", &principal, &sid) ==
          OA_AUTH_OK);
    CHECK(principal.uid == 1000);
    CHECK(principal.role == OA_ROLE_ADMIN);
    CHECK(principal.session_id == sid);
    CHECK(sid > 0);

    oa_session_t session;
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.id == sid);
    CHECK(session.uid == 1000);
    CHECK(session.role == OA_ROLE_ADMIN);
    CHECK(session.state == OA_SESSION_ACTIVE);
    CHECK(session.guest == 0);
    CHECK(session.auth_method == OA_AUTH_PIN);
    CHECK(session.created_at > 0);
    CHECK(session.locked_at == 0);

    oa_principal_t second;
    uint32_t second_sid = 0;
    CHECK(identity_authenticate("yui", "1234", &second, &second_sid) ==
          OA_AUTH_EBUSY);
    CHECK(identity_session_create(1000, OA_AUTH_AUTO, &second, &second_sid) ==
          OA_AUTH_EBUSY);

    CHECK(identity_session_lock(sid) == OA_AUTH_OK);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_LOCKED);
    CHECK(session.locked_at > 0);
    CHECK(identity_principal_from_session(sid, &second) == OA_AUTH_EACCES);
    CHECK(identity_authenticate("yui", "1234", &second, &second_sid) ==
          OA_AUTH_EBUSY);
    CHECK(identity_session_unlock(sid, "bad", &second) ==
          OA_AUTH_EACCES);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_LOCKED);
    CHECK(identity_session_unlock(sid, "1234", &second) == OA_AUTH_OK);
    CHECK(second.uid == 1000 && second.session_id == sid);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_ACTIVE);
    CHECK(session.locked_at == 0);
    CHECK(identity_session_lock(sid) == OA_AUTH_OK);
    CHECK(identity_session_lock(sid) == OA_AUTH_EACCES);

    CHECK(identity_session_logout(sid) == OA_AUTH_OK);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_ENDED);
    CHECK(identity_session_logout(sid) == OA_AUTH_OK);
    CHECK(identity_principal_from_session(sid, &second) == OA_AUTH_EACCES);
    CHECK(identity_session_lock(sid) == OA_AUTH_EACCES);
    CHECK(identity_session_unlock(sid, "1234", &second) ==
          OA_AUTH_EACCES);
    CHECK(identity_session_get(987654, &session) == OA_AUTH_ENOENT);
    CHECK(identity_session_logout(987654) == OA_AUTH_ENOENT);

    CHECK(identity_authenticate("yui", "1234", &second, &second_sid) ==
          OA_AUTH_OK);
    CHECK(second_sid > sid);
    CHECK(identity_session_logout(second_sid) == OA_AUTH_OK);
}

static void test_guest_and_clock(void) {
    reset_default();
    uint64_t now = 5000;
    identity_set_clock(fake_clock, &now);

    oa_principal_t guest;
    uint32_t sid = 0;
    CHECK(identity_session_create(OA_UID_GUEST, OA_AUTH_PIN, &guest,
                                  &sid) == OA_AUTH_EINVAL);
    CHECK(identity_session_create(OA_UID_GUEST, OA_AUTH_GUEST, &guest,
                                  &sid) == OA_AUTH_OK);
    CHECK(guest.uid == OA_UID_GUEST);
    CHECK(guest.role == OA_ROLE_GUEST);
    CHECK(guest.session_id == sid);
    oa_session_t session;
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.guest == 1);
    CHECK(session.role == OA_ROLE_GUEST);
    CHECK(session.auth_method == OA_AUTH_GUEST);
    CHECK(session.created_at == 5250);
    CHECK(identity_principal_from_session(sid, &guest) == OA_AUTH_OK);
    CHECK(identity_authenticate("yui", "1234", &guest, &sid) ==
          OA_AUTH_EBUSY);
    CHECK(identity_session_lock(sid) == OA_AUTH_OK);
    CHECK(identity_session_unlock(sid, "bad", &guest) == OA_AUTH_EACCES);
    CHECK(identity_session_unlock(sid, 0, &guest) == OA_AUTH_OK);
    CHECK(guest.uid == OA_UID_GUEST);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.created_at == 5250);
    CHECK(session.locked_at == 0);
    CHECK(identity_session_logout(sid) == OA_AUTH_OK);
    identity_set_clock(0, 0);
}

static void test_accounts_and_policy(void) {
    reset_default();
    oa_principal_t admin = actor_of(1000, OA_ROLE_ADMIN);
    oa_principal_t standard = actor_of(1001, OA_ROLE_STANDARD);
    oa_principal_t guest = actor_of(OA_UID_GUEST, OA_ROLE_GUEST);

    oa_user_t bad = make_user(999, "bad", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &bad, "1234") == OA_AUTH_EINVAL);
    bad = make_user(OA_UID_GUEST, "guest", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &bad, "1234") == OA_AUTH_EINVAL);
    bad = make_user(1001, "alice", OA_ROLE_GUEST);
    CHECK(identity_user_create(&admin, &bad, "1234") == OA_AUTH_EINVAL);
    bad = make_user(1001, "", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &bad, "1234") == OA_AUTH_EINVAL);
    bad = make_user(1001, "alice", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &bad, "") == OA_AUTH_EINVAL);
    CHECK(identity_user_create(0, &bad, "1234") == OA_AUTH_EINVAL);
    CHECK(identity_user_create(&admin, 0, "1234") == OA_AUTH_EINVAL);

    oa_user_t alice = make_user(1001, "alice", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &alice, "4321") == OA_AUTH_OK);
    CHECK(identity_user_create(&standard, &alice, "4321") ==
          OA_AUTH_EPERM);
    CHECK(identity_user_create(&guest, &alice, "4321") == OA_AUTH_EPERM);
    alice = make_user(1001, "alice2", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &alice, "4321") == OA_AUTH_EBUSY);
    alice = make_user(1002, "alice", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &alice, "4321") == OA_AUTH_EBUSY);

    oa_user_t got;
    CHECK(identity_get_user(1001, &got) == OA_AUTH_OK);
    CHECK(got.role == OA_ROLE_STANDARD);
    CHECK(strcmp(got.name, "alice") == 0);
    CHECK(strlen(got.pin_hash) == OA_IDENTITY_HASH_HEX);

    /* Standard users cannot manage accounts or change others' PINs. */
    CHECK(identity_user_set_pin(&standard, 1000, "0000") ==
          OA_AUTH_EPERM);
    CHECK(identity_user_update(&standard, 1001, &got) == OA_AUTH_EPERM);
    CHECK(identity_user_delete(&standard, 1000) == OA_AUTH_EPERM);
    CHECK(identity_user_delete(&guest, 1000) == OA_AUTH_EPERM);

    /* Admin can reset another user's PIN; self service works for own PIN. */
    CHECK(identity_user_set_pin(&admin, 1001, "9999") == OA_AUTH_OK);
    oa_principal_t principal;
    uint32_t sid = 0;
    CHECK(identity_authenticate("alice", "4321", &principal, &sid) ==
          OA_AUTH_EACCES);
    CHECK(identity_authenticate("alice", "9999", &principal, &sid) ==
          OA_AUTH_OK);
    CHECK(principal.uid == 1001 && principal.role == OA_ROLE_STANDARD);
    CHECK(identity_user_set_pin(&principal, 1001, "7777") == OA_AUTH_OK);
    CHECK(identity_user_set_pin(&principal, 1000, "7777") ==
          OA_AUTH_EPERM);
    CHECK(identity_user_set_pin(&admin, 1001, "") == OA_AUTH_EINVAL);
    CHECK(identity_user_set_pin(&admin, 4040, "1234") == OA_AUTH_ENOENT);
    CHECK(identity_session_logout(sid) == OA_AUTH_OK);
    CHECK(identity_authenticate("alice", "9999", &principal, &sid) ==
          OA_AUTH_EACCES);
    CHECK(identity_authenticate("alice", "7777", &principal, &sid) ==
          OA_AUTH_OK);
    CHECK(identity_session_logout(sid) == OA_AUTH_OK);

    /* Last admin cannot be demoted, disabled or deleted. */
    CHECK(identity_get_user(1000, &got) == OA_AUTH_OK);
    oa_user_t patch = got;
    patch.role = OA_ROLE_STANDARD;
    CHECK(identity_user_update(&admin, 1000, &patch) == OA_AUTH_EBUSY);
    patch = got;
    patch.disabled = 1;
    CHECK(identity_user_update(&admin, 1000, &patch) == OA_AUTH_EBUSY);
    CHECK(identity_user_delete(&admin, 1000) == OA_AUTH_EBUSY);
    patch = got;
    patch.role = OA_ROLE_GUEST;
    CHECK(identity_user_update(&admin, 1000, &patch) == OA_AUTH_EINVAL);

    /* Metadata update works and a second admin can be added/removed. */
    CHECK(identity_get_user(1001, &got) == OA_AUTH_OK);
    patch = got;
    snprintf(patch.display, sizeof(patch.display), "Alice A");
    patch.role = OA_ROLE_ADMIN;
    patch.auto_login = 1;
    CHECK(identity_user_update(&admin, 1001, &patch) == OA_AUTH_OK);
    CHECK(identity_get_user(1001, &got) == OA_AUTH_OK);
    CHECK(strcmp(got.display, "Alice A") == 0);
    CHECK(got.role == OA_ROLE_ADMIN);
    CHECK(got.auto_login == 1);

    oa_user_t bob = make_user(1002, "bob", OA_ROLE_ADMIN);
    CHECK(identity_user_create(&admin, &bob, "1111") == OA_AUTH_OK);
    oa_principal_t bob_actor = actor_of(1002, OA_ROLE_ADMIN);
    CHECK(identity_user_delete(&bob_actor, 1000) == OA_AUTH_OK);
    CHECK(identity_get_user(1000, &got) == OA_AUTH_ENOENT);
    CHECK(identity_get_user(1001, &got) == OA_AUTH_OK);
    patch = got;
    patch.role = OA_ROLE_STANDARD;
    CHECK(identity_user_update(&bob_actor, 1001, &patch) == OA_AUTH_OK);
    CHECK(identity_user_delete(&bob_actor, 1001) == OA_AUTH_OK);
    CHECK(identity_user_delete(&bob_actor, 1001) == OA_AUTH_ENOENT);
    CHECK(identity_get_user(1002, &got) == OA_AUTH_OK);
    patch = got;
    patch.role = OA_ROLE_STANDARD;
    CHECK(identity_user_update(&bob_actor, 1002, &patch) == OA_AUTH_EBUSY);
    CHECK(identity_user_delete(&bob_actor, 1002) == OA_AUTH_EBUSY);

    /* Disabled users cannot login or auto-start. */
    oa_user_t carol = make_user(1003, "carol", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&bob_actor, &carol, "2468") == OA_AUTH_OK);
    CHECK(identity_get_user(1003, &got) == OA_AUTH_OK);
    patch = got;
    patch.disabled = 1;
    CHECK(identity_user_update(&bob_actor, 1003, &patch) == OA_AUTH_OK);
    CHECK(identity_authenticate("carol", "2468", &principal, &sid) ==
          OA_AUTH_EACCES);
    CHECK(identity_session_create(1003, OA_AUTH_AUTO, &principal, &sid) ==
          OA_AUTH_EACCES);
    patch = got;
    patch.disabled = 0;
    CHECK(identity_user_update(&bob_actor, 1003, &patch) == OA_AUTH_OK);
    CHECK(identity_session_create(1003, OA_AUTH_AUTO, &principal, &sid) ==
          OA_AUTH_OK);
    CHECK(principal.uid == 1003 && principal.role == OA_ROLE_STANDARD);
    CHECK(identity_session_logout(sid) == OA_AUTH_OK);

    /* Disabled / missing users and invalid inputs. */
    CHECK(identity_session_create(4242, OA_AUTH_AUTO, &principal, &sid) ==
          OA_AUTH_ENOENT);
    CHECK(identity_session_create(1002, OA_AUTH_GUEST, &principal, &sid) ==
          OA_AUTH_EINVAL);
    CHECK(identity_session_create(1002, OA_AUTH_AUTO, 0, &sid) ==
          OA_AUTH_EINVAL);
    CHECK(identity_user_update(0, 1000, &patch) == OA_AUTH_EINVAL);
    CHECK(identity_user_update(&bob_actor, 4040, &patch) == OA_AUTH_ENOENT);
    CHECK(identity_user_update(&bob_actor, 1002, 0) == OA_AUTH_EINVAL);
    CHECK(identity_user_delete(&bob_actor, 4040) == OA_AUTH_ENOENT);
}

static void test_session_switch(void) {
    reset_default();
    oa_principal_t admin = actor_of(1000, OA_ROLE_ADMIN);
    oa_user_t alice = make_user(1001, "alice", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &alice, "4321") == OA_AUTH_OK);

    oa_principal_t p;
    uint32_t sid = 0;
    CHECK(identity_authenticate("yui", "1234", &p, &sid) == OA_AUTH_OK);
    CHECK(identity_session_switch(sid, "alice", "4321", &p) ==
          OA_AUTH_EACCES); /* switch requires locked session */
    CHECK(identity_session_lock(sid) == OA_AUTH_OK);
    CHECK(identity_session_switch(sid, "alice", "bad", &p) ==
          OA_AUTH_EACCES);
    oa_session_t session;
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_LOCKED);

    oa_principal_t next;
    CHECK(identity_session_switch(sid, "yui", "1234", &next) == OA_AUTH_OK);
    CHECK(next.uid == 1000 && next.session_id == sid);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_ACTIVE);
    CHECK(identity_session_lock(sid) == OA_AUTH_OK);

    CHECK(identity_session_switch(sid, "alice", "4321", &next) == OA_AUTH_OK);
    CHECK(next.uid == 1001 && next.role == OA_ROLE_STANDARD);
    CHECK(next.session_id != sid);
    CHECK(identity_session_get(sid, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_ENDED);
    CHECK(identity_session_get(next.session_id, &session) == OA_AUTH_OK);
    CHECK(session.state == OA_SESSION_ACTIVE);
    CHECK(identity_session_lock(next.session_id) == OA_AUTH_OK);
    CHECK(identity_session_switch(next.session_id, "yui", "0000", &p) ==
          OA_AUTH_EACCES);
    CHECK(identity_session_switch(next.session_id, "yui", "1234", &p) ==
          OA_AUTH_OK);
    CHECK(p.uid == 1000 && p.role == OA_ROLE_ADMIN);
    CHECK(identity_session_logout(p.session_id) == OA_AUTH_OK);
}

static void test_storage_adapter(void) {
    memset(g_saved_users, 0, sizeof(g_saved_users));
    g_saved_count = 0;
    g_saved_next = 0;
    g_save_calls = 0;
    g_load_calls = 0;
    oa_identity_storage_ops_t ops = {.load = mem_load, .save = mem_save};

    CHECK(policy_init(0) == OA_AUTH_OK);
    CHECK(identity_set_storage(0, 0) == OA_AUTH_OK);
    CHECK(identity_set_storage(&ops, (void *)0x1234) == OA_AUTH_OK);
    CHECK(identity_set_storage(&(oa_identity_storage_ops_t){0}, 0) ==
          OA_AUTH_EINVAL);
    identity_set_clock(0, 0);
    CHECK(identity_init(0) == OA_AUTH_OK);
    CHECK(g_load_calls == 1);
    CHECK(g_save_calls == 1);
    CHECK(g_saved_count == 1);

    oa_principal_t admin = actor_of(1000, OA_ROLE_ADMIN);
    oa_user_t bob = make_user(1001, "bob", OA_ROLE_STANDARD);
    CHECK(identity_user_create(&admin, &bob, "4321") == OA_AUTH_OK);
    CHECK(g_save_calls == 2);
    CHECK(g_saved_count == 2);
    CHECK(g_saved_next == 1002);

    /* Re-init reloads persisted accounts instead of recreating defaults. */
    CHECK(identity_init(0) == OA_AUTH_OK);
    CHECK(g_load_calls == 2);
    CHECK(g_save_calls == 2);
    oa_user_t got;
    CHECK(identity_get_user(1001, &got) == OA_AUTH_OK);
    CHECK(strcmp(got.name, "bob") == 0);
    oa_principal_t principal;
    uint32_t sid = 0;
    CHECK(identity_authenticate("bob", "4321", &principal, &sid) ==
          OA_AUTH_OK);
    CHECK(principal.uid == 1001);
    CHECK(identity_session_logout(sid) == OA_AUTH_OK);

    CHECK(identity_set_storage(0, 0) == OA_AUTH_OK);
    CHECK(identity_init(0) == OA_AUTH_OK);
    CHECK(identity_get_user(1001, &got) == OA_AUTH_ENOENT);
    CHECK(identity_get_user(1000, &got) == OA_AUTH_OK);
}

int main(void) {
    test_default_and_sessions();
    test_guest_and_clock();
    test_accounts_and_policy();
    test_session_switch();
    test_storage_adapter();
    if (failures) {
        printf("identity tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("identity tests: all passed\n");
    return 0;
}
