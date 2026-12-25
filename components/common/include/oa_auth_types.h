/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Shared authentication / authorization value types and error codes.
 * No policy or state lives here; identity, policy and audit core libraries
 * include this header so they agree on uid/role/principal shapes.
 */

#ifndef OA_AUTH_TYPES_H
#define OA_AUTH_TYPES_H

#include <stdint.h>

#define OA_UID_ROOT        0u
#define OA_UID_SYSTEM_MIN  1u
#define OA_UID_SYSTEM_MAX  999u
#define OA_UID_USER_MIN    1000u
#define OA_UID_GUEST       65534u

#define OA_AUTH_OK         0
#define OA_AUTH_EPERM      (-1)
#define OA_AUTH_ENOENT     (-2)
#define OA_AUTH_EACCES     (-13)
#define OA_AUTH_EBUSY      (-16)
#define OA_AUTH_EINVAL     (-22)
#define OA_AUTH_ENOSPC     (-28)

/* Coarse service-capability rights (interface-specific semantics):
 * bit 0: basic/self action; bit 1: privileged/admin action (root-only in
 * service-manager phase 1; handler still checks session/policy). */
#define OA_AUTH_RIGHT_BASIC (1u << 0)
#define OA_AUTH_RIGHT_ADMIN (1u << 1)
#define OA_AUTH_RIGHT_ALL   (OA_AUTH_RIGHT_BASIC | OA_AUTH_RIGHT_ADMIN)

typedef enum {
    OA_ROLE_STANDARD = 0,
    OA_ROLE_ADMIN = 1,
    OA_ROLE_GUEST = 2
} oa_role_t;

typedef struct {
    uint32_t uid;
    uint32_t role;
    uint32_t session_id;
} oa_principal_t;

static inline int oa_auth_uid_is_user(uint32_t uid) {
    return uid >= OA_UID_USER_MIN && uid < OA_UID_GUEST;
}

static inline int oa_auth_role_valid(uint32_t role) {
    return role == OA_ROLE_STANDARD || role == OA_ROLE_ADMIN ||
           role == OA_ROLE_GUEST;
}

static inline int oa_auth_uid_is_root(uint32_t uid) {
    return uid == OA_UID_ROOT;
}

#endif
