/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Host unit tests for microkernel service authorization policy.
 */

#include <stdio.h>

#include "service_auth.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void expect_allowed_ex(const char *consumer, const char *interface_id,
                              unsigned int rights, unsigned int uid) {
    if (oa_service_authorize(consumer, interface_id, rights, uid) != 0) {
        printf("FAIL expected allowed: %s -> %s rights=%u uid=%u\n",
               consumer, interface_id, rights, uid);
        failures++;
    }
}

static void expect_denied_ex(const char *consumer, const char *interface_id,
                             unsigned int rights, unsigned int uid) {
    if (oa_service_authorize(consumer, interface_id, rights, uid) == 0) {
        printf("FAIL expected denied: %s -> %s rights=%u uid=%u\n",
               consumer, interface_id, rights, uid);
        failures++;
    }
}

static void expect_allowed(const char *consumer, const char *interface_id) {
    expect_allowed_ex(consumer, interface_id, OA_AUTH_RIGHT_ALL, 0);
}

static void expect_denied(const char *consumer, const char *interface_id) {
    expect_denied_ex(consumer, interface_id, OA_AUTH_RIGHT_ALL, 0);
}

int main(void) {
    static const char *const public_apps[] = {
        "console", "clock", "vfs", "shell", "init",
        "worker", "hello", "rofs", "svctest", "shm",
        "musl-test", "lvgl-test", "yui-test", "blk-test", "dev",
    };
    static const char *const public_interfaces[] = {
        "vfs", "vfs.v1", "console", "console.v1",
        "clock", "clock.v1", "display", "display.v1",
        "net", "net.v1",
    };

    /* Ordinary applications can request the general user services. */
    for (unsigned long i = 0;
         i < sizeof(public_apps) / sizeof(public_apps[0]); i++) {
        for (unsigned long j = 0;
             j < sizeof(public_interfaces) / sizeof(public_interfaces[0]);
             j++) {
            expect_allowed(public_apps[i], public_interfaces[j]);
        }
    }

    /* Existing shell probes must remain able to look up block services. */
    expect_allowed("shell", "block");
    expect_allowed("shell", "block2");
    expect_allowed("shell", "block.v1");
    expect_allowed("init", "block");
    expect_allowed("init", "block2");
    expect_allowed("vfs", "block");
    expect_allowed("vfs", "block2");
    expect_allowed("blk-test", "block");
    expect_allowed("blk-test", "block2");

    /* Ordinary apps cannot obtain block service capabilities. */
    static const char *const blocked_apps[] = {
        "worker", "hello", "rofs", "svctest", "shm",
        "musl-test", "lvgl-test", "yui-test", "console", "clock", "dev",
    };
    for (unsigned long i = 0;
         i < sizeof(blocked_apps) / sizeof(blocked_apps[0]); i++) {
        expect_denied(blocked_apps[i], "block");
        expect_denied(blocked_apps[i], "block2");
        expect_denied(blocked_apps[i], "block.v1");
    }

    expect_denied("", "vfs");
    expect_denied(NULL, "vfs");
    expect_denied("svctest", NULL);

    /* Rights + caller uid rules for auth services. */
    expect_allowed_ex("shell", "policy", OA_AUTH_RIGHT_BASIC, 0);
    expect_allowed_ex("shell", "policy.v1", OA_AUTH_RIGHT_ADMIN, 0);
    expect_denied_ex("shell", "policy", OA_AUTH_RIGHT_BASIC, 1000);
    expect_denied_ex("shell", "policy.v1", OA_AUTH_RIGHT_ALL, 1001);

    expect_allowed_ex("shell", "identity", OA_AUTH_RIGHT_BASIC, 1000);
    expect_allowed_ex("shell", "identity", OA_AUTH_RIGHT_ADMIN, 0);
    expect_denied_ex("userprobe", "identity", OA_AUTH_RIGHT_ADMIN, 1001);
    expect_denied_ex("userprobe", "identity.v1", OA_AUTH_RIGHT_ALL, 1001);
    expect_denied_ex("userprobe", "identity.v1", 0, 1001);

    expect_allowed_ex("login", "audit", OA_AUTH_RIGHT_BASIC, 0);
    expect_allowed_ex("login", "audit", OA_AUTH_RIGHT_BASIC, 1001);
    expect_allowed_ex("shell", "audit.v1", OA_AUTH_RIGHT_ADMIN, 0);
    expect_denied_ex("shell", "audit.v1", OA_AUTH_RIGHT_ADMIN, 1001);
    expect_denied_ex("shell", "audit", OA_AUTH_RIGHT_ALL, 1001);
    expect_allowed_ex("shell", "login", OA_AUTH_RIGHT_BASIC, 1001);
    expect_denied_ex("shell", "login", OA_AUTH_RIGHT_ADMIN, 1001);

    /* Auth rights bits are validated; legacy service rights are opaque. */
    expect_allowed_ex("shell", "vfs", 1u << 8, 0);
    expect_allowed_ex("shell", "console", ~0u, 1000);
    expect_denied_ex("shell", "identity", 1u << 8, 0);
    expect_allowed("shell", "vfs");

    if (failures) {
        printf("service auth tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("service auth tests: ok\n");
    return 0;
}
