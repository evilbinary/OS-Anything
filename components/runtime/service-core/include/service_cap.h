/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Service capability operations.
 *
 * request/derive/revoke work on the registry; bind is the only place that
 * cares whether the provider is reached over IPC or by a local call.
 */

#ifndef OA_SERVICE_CAP_H
#define OA_SERVICE_CAP_H

#include "iface.h"
#include "service_registry.h"

#define SERVICE_CAP_ID 0x1000U

typedef struct {
    char interface_id[SERVICE_ID_MAX + 1];
    int version;
    int binding;
    int endpoint;      /* SERVICE_BINDING_IPC */
    const void *ops;   /* SERVICE_BINDING_DIRECT */
    void *ctx;         /* SERVICE_BINDING_DIRECT */
    unsigned int rights;
    unsigned int cap;  /* kernel cap token (IPC) */
} service_cap_handle_t;

typedef int (*service_cap_derive_fn)(const service_cap_handle_t *parent,
                                     unsigned int rights,
                                     service_cap_handle_t *out);

void service_cap_set_derive_hook(service_cap_derive_fn fn);

int service_cap_request(const service_registry_t *registry,
                        const char *interface_id, int min_version,
                        unsigned int rights, service_cap_handle_t *out);

int service_cap_derive(const service_cap_handle_t *parent,
                       unsigned int rights, service_cap_handle_t *out);

int service_cap_revoke(service_registry_t *registry,
                       const char *interface_id, int owner);

/*
 * Build a callable interface from a granted handle.
 *
 * DIRECT: ops/ctx come from the provider, ipc_ops/ipc_ctx are ignored.
 * IPC:    ipc_ops/ipc_ctx are the local stub, ipc_ctx defaults to the endpoint.
 */
int service_cap_bind(const service_cap_handle_t *handle,
                     const void *ipc_ops, void *ipc_ctx,
                     oa_iface_t *out);

#endif
