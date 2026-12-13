/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "service_core.h"

int service_init(service_t *svc, int runtime) {
    if (!svc) {
        return -22;
    }
    if (runtime != SERVICE_RUNTIME_MICROKERNEL &&
        runtime != SERVICE_RUNTIME_UNIKERNEL) {
        return -22;
    }
    service_registry_init(&svc->registry);
    svc->runtime = runtime;
    svc->binding = runtime == SERVICE_RUNTIME_UNIKERNEL
                       ? SERVICE_BINDING_DIRECT
                       : SERVICE_BINDING_IPC;
    return 0;
}

int service_register(service_t *svc, int owner,
                     const service_provider_t *provider) {
    if (!svc || !provider) {
        return -22;
    }
    service_provider_t p = *provider;
    if (p.binding == 0) {
        p.binding = svc->binding;
    }
    return service_registry_register(&svc->registry, owner, &p);
}
