/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "service_cap.h"

static service_cap_derive_fn g_derive_hook;

void service_cap_set_derive_hook(service_cap_derive_fn fn) {
    g_derive_hook = fn;
}

static void cap_copy_id(char *dst, const char *src) {
    int i = 0;
    while (src[i] && i < SERVICE_ID_MAX) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

int service_cap_request(const service_registry_t *registry,
                        const char *interface_id, int min_version,
                        unsigned int rights, service_cap_handle_t *out) {
    if (!registry || !interface_id || !out) {
        return -22;
    }

    service_info_t info;
    int rc = service_registry_lookup(registry, interface_id, min_version,
                                     &info);
    if (rc < 0) {
        return rc;
    }
    if (rights == 0) {
        rights = info.rights;
    }
    if ((info.rights & rights) != rights) {
        return -1;
    }

    cap_copy_id(out->interface_id, info.interface_id);
    out->version = info.version;
    out->binding = info.binding;
    out->endpoint = info.endpoint;
    out->ops = info.ops;
    out->ctx = info.ctx;
    out->rights = rights;
    out->cap = 0;
    return 0;
}

int service_cap_derive(const service_cap_handle_t *parent,
                       unsigned int rights, service_cap_handle_t *out) {
    if (!parent || !out || rights == 0) {
        return -22;
    }
    if ((parent->rights & rights) != rights) {
        return -1;
    }
    if (g_derive_hook && parent->binding == SERVICE_BINDING_IPC) {
        return g_derive_hook(parent, rights, out);
    }
    *out = *parent;
    out->rights = rights;
    return 0;
}

int service_cap_revoke(service_registry_t *registry,
                       const char *interface_id, int owner) {
    if (!registry || !interface_id) {
        return -22;
    }
    return service_registry_unregister(registry, interface_id, owner);
}

int service_cap_bind(const service_cap_handle_t *handle,
                     const void *ipc_ops, void *ipc_ctx,
                     oa_iface_t *out) {
    if (!handle || !out) {
        return -22;
    }

    oa_iface_t tmp = {0};
    tmp.id = SERVICE_CAP_ID;
    tmp.version = (oa_u32_t)handle->version;
    tmp.kind = OA_IFACE_KIND_SERVICE;
    tmp.binding = (oa_u32_t)handle->binding;
    tmp.rights = (oa_u64_t)handle->rights;

    if (handle->binding == SERVICE_BINDING_DIRECT) {
        if (!handle->ops) {
            return -95;
        }
        tmp.ops = handle->ops;
        tmp.ctx = handle->ctx;
    } else if (handle->binding == SERVICE_BINDING_IPC) {
        if (!ipc_ops) {
            return -95;
        }
        tmp.ops = ipc_ops;
        tmp.ctx = ipc_ctx ? ipc_ctx
                          : (void *)(unsigned long)handle->endpoint;
    } else {
        return -95;
    }
    *out = tmp;
    return 0;
}
