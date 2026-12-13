/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Microkernel service process entry.
 *
 * service_init() selects the IPC binding; this file only supplies the
 * microkernel hooks (endpoint ownership and cap grant) and the recv/reply
 * loop.  The registry/cap/dispatcher stay transport-neutral.
 */

#include "mk.h"
#include "service_core.h"
#include "service_server.h"
#include "service_wire.h"

typedef char service_msg_size_check[
    (MK_MSG_WORDS == SERVICE_MSG_WORDS) ? 1 : -1];

static int mk_endpoint_owner_hook(void *ctx, int endpoint) {
    (void)ctx;
    return (int)mk_endpoint_owner(endpoint);
}

static int mk_grant_hook(void *ctx, int consumer, int endpoint,
                         unsigned int rights) {
    (void)ctx;
    (void)rights;
    long rc = mk_cap_grant(consumer, endpoint);
    return rc < 0 ? (int)rc : 0;
}

static int mk_revoke_hook(void *ctx, int consumer, int endpoint,
                          unsigned int rights) {
    (void)ctx;
    (void)rights;
    long rc = mk_cap_revoke(consumer, endpoint);
    return rc < 0 ? (int)rc : 0;
}

int main(void) {
    static service_t svc;
    static service_server_t server;

    if (service_init(&svc, SERVICE_RUNTIME_MICROKERNEL) < 0) {
        mk_exit(1);
    }

    service_server_hooks_t hooks = {
        .endpoint_owner = mk_endpoint_owner_hook,
        .grant = mk_grant_hook,
        .revoke = mk_revoke_hook,
        .ctx = 0,
    };
    service_server_init(&server, &svc, &hooks);

    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_SERVICE, &msg) < 0) {
            break;
        }

        service_msg_t smsg;
        smsg.label = msg.label;
        smsg.from = msg.from;
        smsg.code = 0;
        for (int i = 0; i < SERVICE_MSG_WORDS; i++) {
            smsg.words[i] = msg.words[i];
        }

        service_server_dispatch(&server, &smsg);

        msg.code = smsg.code;
        for (int i = 0; i < SERVICE_MSG_WORDS; i++) {
            msg.words[i] = smsg.words[i];
        }
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }

    mk_exit(1);
    return 0;
}
