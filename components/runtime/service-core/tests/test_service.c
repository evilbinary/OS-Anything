/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Host unit tests for service-core: registry, cap and server dispatch.
 */

#include <stdio.h>
#include <string.h>

#include "service_core.h"
#include "service_cap.h"
#include "service_server.h"
#include "service_wire.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void put_id(service_msg_t *msg, int first, const char *id) {
    unsigned char *dst = (unsigned char *)&msg->words[first];
    unsigned long cap =
        (unsigned long)(SERVICE_MSG_WORDS - first) * sizeof(unsigned long);
    unsigned long i = 0;
    while (id[i] && i + 1 < cap) {
        dst[i] = (unsigned char)id[i];
        i++;
    }
    dst[i] = 0;
}

static void get_id(const service_msg_t *msg, int first, char *out,
                   unsigned long max) {
    const unsigned char *src = (const unsigned char *)&msg->words[first];
    unsigned long cap =
        (unsigned long)(SERVICE_MSG_WORDS - first) * sizeof(unsigned long);
    unsigned long i = 0;
    while (i < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
}

static int g_ep_owner[8];
static int g_grant_count;
static int g_revoke_count;
static int g_revoke_ep_count;
static int g_allow = 1;

static int hook_owner(void *ctx, int endpoint) {
    (void)ctx;
    if (endpoint < 0 || endpoint >= 8) {
        return -1;
    }
    return g_ep_owner[endpoint];
}

static int hook_grant(void *ctx, int consumer, int endpoint,
                      unsigned int rights) {
    (void)ctx;
    (void)consumer;
    (void)endpoint;
    (void)rights;
    g_grant_count++;
    return g_grant_count;
}

static int g_dead_consumer[64];

static int hook_alive(void *ctx, int pid) {
    (void)ctx;
    if (pid <= 0 || pid >= 64) {
        return 1;
    }
    return !g_dead_consumer[pid];
}

static int hook_authorize(void *ctx, int consumer, const char *interface_id,
                          unsigned int rights) {
    (void)ctx;
    (void)consumer;
    (void)interface_id;
    (void)rights;
    return g_allow ? 0 : -1;
}

static int hook_revoke(void *ctx, int consumer, int endpoint,
                       unsigned int rights) {
    (void)ctx;
    (void)consumer;
    (void)endpoint;
    (void)rights;
    g_revoke_count++;
    return 0;
}

static int hook_revoke_endpoint(void *ctx, int endpoint) {
    (void)ctx;
    (void)endpoint;
    g_revoke_ep_count++;
    return 0;
}

static int g_derive_count;

static int hook_derive(const service_cap_handle_t *parent,
                       unsigned int rights, service_cap_handle_t *out) {
    g_derive_count++;
    *out = *parent;
    out->rights = rights;
    out->cap = parent->cap + 100;
    return 0;
}

static void test_registry(void) {
    service_t svc;
    CHECK(service_init(&svc, SERVICE_RUNTIME_MICROKERNEL) == 0);

    service_provider_t direct = {
        .interface_id = "fs.v1",
        .version = 2,
        .binding = SERVICE_BINDING_DIRECT,
        .ops = (const void *)0x1234,
        .ctx = (void *)0x5678,
        .rights = OA_RIGHT_READ | OA_RIGHT_WRITE,
    };
    CHECK(service_register(&svc, 0, &direct) == 0);

    service_info_t info;
    CHECK(service_registry_lookup(&svc.registry, "fs.v1", 1, &info) == 0);
    CHECK(info.version == 2);
    CHECK(info.binding == SERVICE_BINDING_DIRECT);
    CHECK(info.ops == (const void *)0x1234);
    CHECK(info.ctx == (void *)0x5678);

    /* same owner can update */
    direct.version = 3;
    CHECK(service_register(&svc, 0, &direct) == 0);
    CHECK(service_registry_lookup(&svc.registry, "fs.v1", 3, &info) == 0);
    CHECK(info.version == 3);

    /* version too low */
    CHECK(service_registry_lookup(&svc.registry, "fs.v1", 4, &info) == -95);

    /* wrong type / missing fields */
    service_provider_t bad = direct;
    bad.binding = SERVICE_BINDING_IPC;
    bad.endpoint = 0;
    CHECK(service_registry_register(&svc.registry, 1, &bad) == -22);
    bad.binding = SERVICE_BINDING_DIRECT;
    bad.ops = 0;
    CHECK(service_registry_register(&svc.registry, 1, &bad) == -22);

    /* long id */
    char long_id[SERVICE_ID_MAX + 2];
    memset(long_id, 'a', sizeof(long_id) - 1);
    long_id[sizeof(long_id) - 1] = 0;
    service_provider_t too_long = direct;
    too_long.interface_id = long_id;
    CHECK(service_registry_register(&svc.registry, 1, &too_long) == -22);

    /* full registry */
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        char id[16];
        snprintf(id, sizeof(id), "s%d", i);
        service_provider_t p = {
            .interface_id = id,
            .version = 1,
            .binding = SERVICE_BINDING_DIRECT,
            .ops = (const void *)0x1,
        };
        int rc = service_registry_register(&svc.registry, 1, &p);
        if (rc == -12) {
            break;
        }
        CHECK(rc == 0);
    }
    service_provider_t extra = {
        .interface_id = "extra",
        .version = 1,
        .binding = SERVICE_BINDING_DIRECT,
        .ops = (const void *)0x1,
    };
    CHECK(service_registry_register(&svc.registry, 1, &extra) == -12);

    // reset for cap tests
    CHECK(service_init(&svc, SERVICE_RUNTIME_MICROKERNEL) == 0);
    service_provider_t ipc = {
        .interface_id = "vfs",
        .version = 1,
        .binding = SERVICE_BINDING_IPC,
        .endpoint = 3,
        .rights = OA_RIGHT_READ | OA_RIGHT_WRITE,
    };
    CHECK(service_register(&svc, 10, &ipc) == 0);

    service_cap_handle_t cap;
    CHECK(service_cap_request(&svc.registry, "vfs", 1,
                              OA_RIGHT_READ, &cap) == 0);
    CHECK(cap.endpoint == 3);
    CHECK(cap.rights == OA_RIGHT_READ);
    CHECK(service_cap_request(&svc.registry, "vfs", 1,
                              OA_RIGHT_EXEC, &cap) == -1);
    CHECK(service_cap_request(&svc.registry, "vfs", 2, 0, &cap) == -95);

    service_cap_handle_t derived;
    CHECK(service_cap_derive(&cap, OA_RIGHT_READ, &derived) == 0);
    CHECK(service_cap_derive(&cap, OA_RIGHT_EXEC, &derived) == -1);
    CHECK(service_cap_derive(&cap, 0, &derived) == -22);

    g_derive_count = 0;
    cap.cap = 7;
    service_cap_set_derive_hook(hook_derive);
    CHECK(service_cap_derive(&cap, OA_RIGHT_READ, &derived) == 0);
    CHECK(g_derive_count == 1);
    CHECK(derived.cap == 107);
    CHECK(derived.rights == OA_RIGHT_READ);
    service_cap_set_derive_hook(0);

    oa_iface_t iface;
    memset(&iface, 0x5a, sizeof(iface));
    CHECK(service_cap_bind(&cap, (const void *)0x99,
                           (void *)0x77, &iface) == 0);
    CHECK(iface.ops == (const void *)0x99);
    CHECK(iface.ctx == (void *)0x77);
    CHECK(iface.kind == OA_IFACE_KIND_SERVICE);

    service_cap_handle_t direct_cap;
    CHECK(service_cap_request(&svc.registry, "vfs", 1, 0,
                              &direct_cap) == 0);
    direct_cap.binding = SERVICE_BINDING_DIRECT;
    direct_cap.ops = (const void *)0x44;
    direct_cap.ctx = (void *)0x55;
    oa_iface_t direct_iface;
    CHECK(service_cap_bind(&direct_cap, 0, 0, &direct_iface) == 0);
    CHECK(direct_iface.ops == (const void *)0x44);
    CHECK(direct_iface.ctx == (void *)0x55);

    /* failed bind must not write out */
    direct_cap.ops = 0;
    oa_iface_t sentinel;
    memset(&sentinel, 0x5a, sizeof(sentinel));
    oa_iface_t before = sentinel;
    CHECK(service_cap_bind(&direct_cap, 0, 0, &sentinel) == -95);
    CHECK(memcmp(&sentinel, &before, sizeof(sentinel)) == 0);

    /* revoke works even when stopped */
    CHECK(service_registry_set_state(&svc.registry, "vfs",
                                     SERVICE_STATE_STOPPED) == 0);
    CHECK(service_registry_set_state(&svc.registry, "vfs", 99) == -22);
    CHECK(service_registry_lookup(&svc.registry, "vfs", 0, &info) == -2);
    CHECK(service_cap_revoke(&svc.registry, "vfs", 10) == 0);
    CHECK(service_registry_lookup(&svc.registry, "vfs", 0, &info) == -2);
}

static void test_server(void) {
    service_t svc;
    service_server_t srv;
    service_server_hooks_t hooks = {
        .endpoint_owner = hook_owner,
        .grant = hook_grant,
        .revoke = hook_revoke,
        .revoke_endpoint = hook_revoke_endpoint,
        .authorize = hook_authorize,
        .alive = hook_alive,
        .ctx = 0,
    };
    CHECK(service_init(&svc, SERVICE_RUNTIME_MICROKERNEL) == 0);
    service_server_init(&srv, &svc, &hooks);

    g_ep_owner[1] = 10;
    g_grant_count = 0;
    g_revoke_count = 0;
    g_revoke_ep_count = 0;

    service_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_REGISTER;
    msg.from = 10;
    msg.words[0] = 1;
    msg.words[1] = 1;
    put_id(&msg, 2, "vfs");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(msg.code == 0);

    service_info_t info;
    CHECK(service_registry_lookup(&svc.registry, "vfs", 1, &info) == 0);
    CHECK(info.endpoint == 1);
    CHECK(info.owner == 10);

    /* spoofed endpoint owner */
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_REGISTER;
    msg.from = 11;
    msg.words[0] = 1;
    msg.words[1] = 1;
    put_id(&msg, 2, "vfs");
    CHECK(service_server_dispatch(&srv, &msg) == -1);

    /* authorization deny */
    g_allow = 0;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_CAP_REQUEST;
    msg.from = 20;
    msg.words[0] = 1;
    msg.words[1] = OA_RIGHT_READ;
    put_id(&msg, 2, "vfs");
    CHECK(service_server_dispatch(&srv, &msg) == -1);
    CHECK(g_grant_count == 0);
    g_allow = 1;

    /* cap request + grant */
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_CAP_REQUEST;
    msg.from = 20;
    msg.words[0] = 1;
    msg.words[1] = OA_RIGHT_READ;
    put_id(&msg, 2, "vfs");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(msg.words[0] == 1);
    CHECK(msg.words[1] == 1);
    CHECK(msg.words[2] == (unsigned long)OA_RIGHT_READ);
    CHECK(msg.words[3] == SERVICE_BINDING_IPC);
    CHECK(msg.words[5] == 1);
    CHECK(g_grant_count == 1);

    /* list packed metadata */
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_LIST;
    msg.from = 20;
    msg.words[0] = 0;
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK((msg.words[0] & 0xffffUL) == 1);
    CHECK(((msg.words[0] >> 16) & 0xffffUL) == 10);
    CHECK((msg.words[1] & 0xffffUL) == 1);
    CHECK(((msg.words[1] >> 16) & 0xffUL) == SERVICE_BINDING_IPC);
    CHECK(((msg.words[1] >> 24) & 0xffUL) == SERVICE_STATE_RUNNING);
    CHECK(msg.words[2] == (unsigned long)SERVICE_RIGHTS_ALL);
    char id[32];
    get_id(&msg, 3, id, sizeof(id));
    CHECK(strcmp(id, "vfs") == 0);

    /* dead provider: list reaps and revokes grants */
    g_ep_owner[1] = 0;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_LIST;
    msg.from = 20;
    msg.words[0] = 0;
    CHECK(service_server_dispatch(&srv, &msg) == -2);
    CHECK(g_revoke_count == 1);
    CHECK(g_revoke_ep_count == 1);

    /* revoke via wire removes interface and revokes grants */
    g_ep_owner[2] = 10;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_REGISTER;
    msg.from = 10;
    msg.words[0] = 2;
    msg.words[1] = 1;
    put_id(&msg, 2, "console");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_CAP_REQUEST;
    msg.from = 21;
    msg.words[0] = 1;
    msg.words[1] = 0;
    put_id(&msg, 2, "console");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(g_grant_count == 2);
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_CAP_REVOKE;
    msg.from = 10;
    put_id(&msg, 0, "console");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(g_revoke_count == 2);
    CHECK(g_revoke_ep_count == 2);

    /* Endpoint reuse by a new provider must revoke old consumer grants but
     * keep the new provider's endpoint capability intact. */
    g_ep_owner[3] = 10;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_REGISTER;
    msg.from = 10;
    msg.words[0] = 3;
    msg.words[1] = 1;
    put_id(&msg, 2, "reused");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_CAP_REQUEST;
    msg.from = 22;
    msg.words[0] = 1;
    msg.words[1] = 0;
    put_id(&msg, 2, "reused");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(g_grant_count == 3);

    g_ep_owner[3] = 11;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_LIST;
    msg.from = 22;
    msg.words[0] = 0;
    CHECK(service_server_dispatch(&srv, &msg) == -2);
    CHECK(g_revoke_count == 3);
    CHECK(g_revoke_ep_count == 2);

    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_REGISTER;
    msg.from = 11;
    msg.words[0] = 3;
    msg.words[1] = 1;
    put_id(&msg, 2, "reused");
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(g_revoke_ep_count == 2);
    /* Same-owner re-register must not revoke its live endpoint cap. */
    msg.from = 11;
    msg.words[1] = 2;
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(g_revoke_ep_count == 2);
    CHECK(service_registry_lookup(&svc.registry, "reused", 2, &info) == 0);
    CHECK(info.owner == 11);
    CHECK(info.version == 2);

    /* Repeated cap requests refresh one grant entry, and grants held by a
     * dead consumer are revoked on the next dispatch. */
    for (int pass = 0; pass < 2; pass++) {
        memset(&msg, 0, sizeof(msg));
        msg.label = SERVICE_OP_CAP_REQUEST;
        msg.from = 30;
        msg.words[0] = 1;
        msg.words[1] = OA_RIGHT_READ;
        put_id(&msg, 2, "reused");
        CHECK(service_server_dispatch(&srv, &msg) == 0);
    }
    int held = 0;
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        if (srv.grants[i].consumer == 30 && srv.grants[i].endpoint == 3) {
            held++;
            CHECK(srv.grants[i].rights == OA_RIGHT_READ);
        }
    }
    CHECK(held == 1);
    int revokes_before = g_revoke_count;
    g_dead_consumer[30] = 1;
    memset(&msg, 0, sizeof(msg));
    msg.label = SERVICE_OP_LIST;
    msg.from = 20;
    msg.words[0] = 0;
    CHECK(service_server_dispatch(&srv, &msg) == 0);
    CHECK(g_revoke_count == revokes_before + 1);
    held = 0;
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        if (srv.grants[i].consumer == 30) {
            held++;
        }
    }
    CHECK(held == 0);
    g_dead_consumer[30] = 0;
}

int main(void) {
    test_registry();
    test_server();
    if (failures) {
        printf("service-core tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("service-core tests: ok\n");
    return 0;
}
