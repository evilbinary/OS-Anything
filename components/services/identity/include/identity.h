/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Identity core: accounts, salted PIN hashes, roles, runtime sessions and
 * principal values.  It never forks/execs/kills processes and never issues
 * kernel capability tokens; plugins provide storage/clock adapters.
 */

#ifndef OA_IDENTITY_H
#define OA_IDENTITY_H

#include <stdint.h>

#include "oa_auth_types.h"

#define OA_IDENTITY_MAX_USERS 16
#define OA_IDENTITY_MAX_SESSIONS 8
#define OA_IDENTITY_NAME_MAX 32
#define OA_IDENTITY_DISPLAY_MAX 40
#define OA_IDENTITY_AVATAR_MAX 16
#define OA_IDENTITY_SALT_HEX 16
#define OA_IDENTITY_HASH_HEX 64
#define OA_IDENTITY_PIN_MAX 64
#define OA_IDENTITY_PIN_ITERS_DEFAULT 1000u

typedef struct {
    uint32_t uid;
    char name[OA_IDENTITY_NAME_MAX];
    char display[OA_IDENTITY_DISPLAY_MAX];
    uint8_t role;
    uint8_t auto_login;
    uint8_t disabled;
    char avatar[OA_IDENTITY_AVATAR_MAX];
    char pin_salt[OA_IDENTITY_SALT_HEX + 1];
    char pin_hash[OA_IDENTITY_HASH_HEX + 1];
    uint64_t pin_iters;
} oa_user_t;

typedef enum {
    OA_SESSION_ACTIVE = 1,
    OA_SESSION_LOCKED = 2,
    OA_SESSION_ENDED = 3,
    OA_SESSION_BACKGROUND = 4
} oa_session_state_t;

typedef enum {
    OA_AUTH_PIN = 1,
    OA_AUTH_AUTO = 2,
    OA_AUTH_GUEST = 3
} oa_auth_method_t;

typedef struct {
    uint32_t id;
    uint32_t uid;
    uint8_t role;
    uint8_t state;
    uint8_t guest;
    uint8_t auth_method;
    uint64_t created_at;
    uint64_t locked_at;
} oa_session_t;

/*
 * Storage adapter: load() returns >0 user count on success, 0 when no
 * persisted users exist.  save() persists users and next_uid.  The default
 * when no adapter/none loaded creates the built-in admin yui/1234 (uid 1000).
 */
typedef struct {
    int (*load)(void *ctx, oa_user_t *users, int max_users,
                uint32_t *next_uid);
    int (*save)(void *ctx, const oa_user_t *users, int user_count,
                uint32_t next_uid);
} oa_identity_storage_ops_t;

int identity_init(const char *store_path);
int identity_set_storage(const oa_identity_storage_ops_t *ops, void *ctx);
void identity_set_clock(uint64_t (*clock_ms)(void *ctx), void *ctx);

/* Read-only queries. */
int identity_get_user(uint32_t uid, oa_user_t *out);
int identity_find_uid(const char *name, uint32_t *out_uid);
int identity_list_users(oa_user_t *out, int max);
int identity_uid_home(uint32_t uid, char *buf, unsigned long cap);
uint32_t identity_next_uid(void);

/* Login / runtime session lifecycle. */
int identity_authenticate(const char *name, const char *pin,
                          oa_principal_t *out_principal,
                          uint32_t *out_session_id);
int identity_session_create(uint32_t uid, uint8_t method,
                            oa_principal_t *out_principal,
                            uint32_t *out_session_id);
int identity_session_lock(uint32_t session_id);
int identity_session_unlock(uint32_t session_id, const char *pin,
                            oa_principal_t *out_principal);
int identity_session_switch(uint32_t old_session_id, const char *name,
                            const char *pin,
                            oa_principal_t *out_principal);
int identity_session_logout(uint32_t session_id);
int identity_session_get(uint32_t session_id, oa_session_t *out);
int identity_principal_from_session(uint32_t session_id,
                                    oa_principal_t *out);

/* Account management: gated by policy_check(USER_ADMIN) except self PIN. */
int identity_user_create(const oa_principal_t *actor,
                         const oa_user_t *user, const char *pin);
int identity_user_update(const oa_principal_t *actor,
                         uint32_t uid, const oa_user_t *patch);
int identity_user_delete(const oa_principal_t *actor, uint32_t uid);
int identity_user_set_pin(const oa_principal_t *actor,
                          uint32_t uid, const char *new_pin);

/*
 * Stateless storage helpers used by the VFS-backed users.json service
 * adapter.  Format writes the version-1 compact JSON document; parse
 * validates and fills users/next_uid/out_count.  PIN plaintext is never
 * stored (only salt/hash/iters).
 */
int identity_store_format(const oa_user_t *users, int user_count,
                          uint32_t next_uid, char *buf,
                          unsigned long cap, unsigned long *out_len);
int identity_store_parse(const char *buf, unsigned long len,
                         oa_user_t *users, int max_users,
                         uint32_t *next_uid, int *out_count);

#endif
