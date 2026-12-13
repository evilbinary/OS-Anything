/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Service runtime entry.
 *
 * service_init() is the only place that turns a runtime type into a binding:
 * microkernel providers publish IPC endpoints, unikernel providers publish
 * local ops/ctx.  Everything else (register/lookup/request/bind) is shared.
 */

#ifndef OA_SERVICE_CORE_H
#define OA_SERVICE_CORE_H

#include "service_registry.h"

typedef struct {
    service_registry_t registry;
    int runtime;
    int binding;
} service_t;

int service_init(service_t *svc, int runtime);

int service_register(service_t *svc, int owner,
                     const service_provider_t *provider);

#endif
