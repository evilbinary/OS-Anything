/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * IPC service consumer protocol used by libuser backend/ipc.
 */

#ifndef OA_LIBUSER_SERVICE_H
#define OA_LIBUSER_SERVICE_H

#include "service_cap.h"

#define MK_SERVICE_NAME_MAX 23
#define MK_SERVICE_MAX 8

#define MK_OP_SERVICE_REGISTER 1
#define MK_OP_SERVICE_LOOKUP 2
#define MK_OP_SERVICE_UNREGISTER 3
#define MK_OP_SERVICE_LIST 4
#define MK_OP_SERVICE_CAP_REVOKE 5
#define MK_OP_SERVICE_STOP 6
#define MK_OP_SERVICE_START 7
#define MK_OP_SERVICE_RESTART 8

long mk_service_register(const char *name, int version, int ep);
long mk_service_register_rights(const char *name, int version, int ep,
                                unsigned int rights);
long mk_service_lookup(const char *name, int min_version, int *ep,
                       int *version);
long mk_service_unregister(const char *name);
long mk_service_stop(const char *name);
long mk_service_start(const char *name);
long mk_service_restart(const char *name);
long mk_service_list(int index, char *name, unsigned long max,
                     int *version, int *ep);
long mk_service_list_info(int index, service_info_t *out);

int oa_service_cap_request(const char *name, int min_version,
                           unsigned int rights, service_cap_handle_t *out);
int oa_service_open(const char *name, int min_version, unsigned int rights,
                    oa_iface_t *out);

typedef struct {
    long (*write)(void *ctx, const char *text, unsigned long len);
    long (*read_line)(void *ctx, char *buf, unsigned long max);
} mk_console_ops_t;

typedef struct {
    long (*get)(void *ctx);
    long (*sleep)(void *ctx, unsigned long ms);
} mk_clock_ops_t;

extern const mk_console_ops_t console_ipc_ops;
extern const mk_clock_ops_t clock_ipc_ops;

void mk_console_set_endpoint(int ep);
void mk_clock_set_endpoint(int ep);

long mk_cap_grant(int target_pid, int ep, unsigned int rights);
long mk_cap_revoke(int target_pid, int ep);
long mk_cap_revoke_endpoint(int ep);
long mk_cap_derive(unsigned int parent, unsigned int rights);
long mk_cap_revoke_token(unsigned int token);
long mk_endpoint_owner(int ep);

#endif
