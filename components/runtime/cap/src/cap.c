/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "cap.h"

oa_status_t cap_init(oa_iface_t *cap, oa_u32_t id, oa_u32_t version,
                     oa_u32_t kind, oa_u32_t binding, const void *ops,
                     void *ctx, oa_u64_t rights) {
    if (!cap || id == 0 || version == 0 || !ops) {
        return OA_EINVAL;
    }
    cap->id = id;
    cap->version = version;
    cap->kind = kind;
    cap->binding = binding;
    cap->ops = ops;
    cap->ctx = ctx;
    cap->rights = rights;
    return OA_OK;
}

int cap_valid(const oa_iface_t *cap) {
    return cap && cap->id != 0 && cap->version != 0 && cap->ops != 0;
}

oa_status_t cap_check_rights(const oa_iface_t *cap, oa_u64_t rights) {
    if (!cap_valid(cap)) {
        return OA_EINVAL;
    }
    if ((cap->rights & rights) != rights) {
        return OA_EPERM;
    }
    return OA_OK;
}

oa_status_t cap_derive(const oa_iface_t *parent, oa_u64_t rights,
                       oa_iface_t *out) {
    if (!cap_valid(parent) || !out) {
        return OA_EINVAL;
    }
    if ((parent->rights & rights) != rights) {
        return OA_EPERM;
    }
    if ((parent->rights & OA_RIGHT_GRANT) == 0) {
        return OA_EPERM;
    }
    *out = *parent;
    out->rights = rights;
    return OA_OK;
}

void cap_drop(oa_iface_t *cap) {
    if (!cap) {
        return;
    }
    cap->id = 0;
    cap->version = 0;
    cap->kind = 0;
    cap->binding = 0;
    cap->ops = 0;
    cap->ctx = 0;
    cap->rights = 0;
}
