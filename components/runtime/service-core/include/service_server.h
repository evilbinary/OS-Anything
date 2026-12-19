/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Transport-neutral service dispatcher.
 *
 * A microkernel entry feeds mk_msg_t through this dispatcher; a unikernel
 * calls the registry/cap API directly.  The dispatcher never calls IPC.
 */

#ifndef OA_SERVICE_SERVER_H
#define OA_SERVICE_SERVER_H

#include "service_core.h"

#if defined(__arm__) && !defined(__aarch64__)
#define SERVICE_MSG_WORDS 10
#else
#define SERVICE_MSG_WORDS 6
#endif
#define SERVICE_GRANTS_MAX 32

typedef struct {
    unsigned long label;
    unsigned long words[SERVICE_MSG_WORDS];
    long from;
    long code;
} service_msg_t;

typedef struct {
    int (*endpoint_owner)(void *ctx, int endpoint);
    int (*grant)(void *ctx, int consumer, int endpoint,
                 unsigned int rights);
    int (*revoke)(void *ctx, int consumer, int endpoint,
                  unsigned int rights);
    int (*revoke_endpoint)(void *ctx, int endpoint);
    int (*authorize)(void *ctx, int consumer, const char *interface_id,
                     unsigned int rights);
    int (*kill)(void *ctx, int pid);
    int (*spawn)(void *ctx, const char *image);
    void *ctx;
} service_server_hooks_t;

typedef struct {
    int consumer;
    int endpoint;
    unsigned int rights;
} service_grant_t;

typedef struct {
    service_t *svc;
    service_server_hooks_t hooks;
    service_grant_t grants[SERVICE_GRANTS_MAX];
} service_server_t;

void service_server_init(service_server_t *srv, service_t *svc,
                         const service_server_hooks_t *hooks);

int service_server_dispatch(service_server_t *srv, service_msg_t *msg);

#endif
