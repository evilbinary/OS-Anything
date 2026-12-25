/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Service capability request policy for the microkernel service process.
 */

#ifndef OA_SERVICE_AUTH_H
#define OA_SERVICE_AUTH_H

#include "oa_auth_types.h"

static int oa_service_name_eq(const char *a, const char *b) {
    if (!a || !b) {
        return 0;
    }
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int oa_service_id_starts_with(const char *s, const char *prefix) {
    if (!s || !prefix) {
        return 0;
    }
    while (*prefix) {
        if (*s != *prefix) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

/* Return 0 when consumer_name/uid may request interface_id with rights, else
 * -1.  Public services are open to EL0 apps holding the service endpoint
 * capability; block providers keep their consumer allowlist; policy IPC is
 * root-only; privileged (ADMIN) rights for identity/audit/login are root-only
 * in phase 1, while their BASIC rights are open (identity/audit handlers
 * still enforce session/policy checks). */
static int oa_service_authorize(const char *consumer_name,
                                const char *interface_id,
                                unsigned int rights,
                                unsigned int consumer_uid) {
    if (!consumer_name || !consumer_name[0] || !interface_id) {
        return -1;
    }
    if (oa_service_id_starts_with(interface_id, "block")) {
        return (oa_service_name_eq(consumer_name, "vfs") ||
                oa_service_name_eq(consumer_name, "blk-test") ||
                oa_service_name_eq(consumer_name, "shell") ||
                oa_service_name_eq(consumer_name, "init"))
                   ? 0
                   : -1;
    }
    if (oa_service_id_starts_with(interface_id, "policy") ||
        oa_service_id_starts_with(interface_id, "audit") ||
        oa_service_id_starts_with(interface_id, "identity") ||
        oa_service_id_starts_with(interface_id, "login")) {
        if (rights == 0) {
            rights = OA_AUTH_RIGHT_ALL;
        }
        if ((rights & ~OA_AUTH_RIGHT_ALL) != 0) {
            return -1;
        }
        int is_root = consumer_uid == 0;
        if (oa_service_id_starts_with(interface_id, "policy")) {
            return is_root ? 0 : -1;
        }
        if ((rights & OA_AUTH_RIGHT_ADMIN) != 0 && !is_root) {
            return -1;
        }
        return 0;
    }
    /* Other services keep opaque service-core rights (legacy providers
     * register SERVICE_RIGHTS_ALL). */
    return 0;
}

#endif /* OA_SERVICE_AUTH_H */
