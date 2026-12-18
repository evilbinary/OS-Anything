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

/* Return 0 when consumer_name may look up/grant interface_id, else -1.
 * Public services are open to every EL0 app that holds the service endpoint
 * capability.  Block providers remain restricted to the VFS, block test and
 * the service manager/shell lookup paths. */
static int oa_service_authorize(const char *consumer_name,
                                const char *interface_id) {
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
    return 0;
}

#endif /* OA_SERVICE_AUTH_H */
