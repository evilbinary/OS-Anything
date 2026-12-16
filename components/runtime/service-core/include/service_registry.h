/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Transport-neutral service registry.
 *
 * A provider is either an IPC endpoint (microkernel) or local ops/ctx
 * (unikernel).  The registry stores both forms and never calls IPC itself.
 */

#ifndef OA_SERVICE_REGISTRY_H
#define OA_SERVICE_REGISTRY_H

#define SERVICE_REGISTRY_MAX 12
#define SERVICE_ID_MAX 23

#define SERVICE_STATE_STARTING 1
#define SERVICE_STATE_RUNNING 2
#define SERVICE_STATE_STOPPED 3
#define SERVICE_STATE_FAILED 4

#define SERVICE_RUNTIME_MICROKERNEL 1
#define SERVICE_RUNTIME_UNIKERNEL 2

#define SERVICE_BINDING_DIRECT 1
#define SERVICE_BINDING_IPC 2

#define SERVICE_RIGHTS_ALL (~0u)

typedef struct {
    const char *interface_id;
    int version;
    int binding;       /* 0 = use the runtime default */
    int endpoint;      /* SERVICE_BINDING_IPC */
    const void *ops;   /* SERVICE_BINDING_DIRECT */
    void *ctx;         /* SERVICE_BINDING_DIRECT */
    unsigned int rights;
} service_provider_t;

typedef struct {
    int used;
    char interface_id[SERVICE_ID_MAX + 1];
    int version;
    int binding;
    int endpoint;
    const void *ops;
    void *ctx;
    int owner;
    unsigned int rights;
    int state;
} service_entry_t;

typedef struct {
    char interface_id[SERVICE_ID_MAX + 1];
    int version;
    int binding;
    int endpoint;
    const void *ops;
    void *ctx;
    int owner;
    unsigned int rights;
    int state;
} service_info_t;

typedef struct {
    service_entry_t entries[SERVICE_REGISTRY_MAX];
} service_registry_t;

void service_registry_init(service_registry_t *sm);

int service_registry_register(service_registry_t *sm, int owner,
                              const service_provider_t *provider);

int service_registry_unregister(service_registry_t *sm,
                                const char *interface_id, int owner);

int service_registry_lookup(const service_registry_t *sm,
                            const char *interface_id, int min_version,
                            service_info_t *out);

int service_registry_list(const service_registry_t *sm, int index,
                          service_info_t *out);

int service_registry_set_state(service_registry_t *sm,
                               const char *interface_id, int state);

#endif
