/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "iface.h"

oa_status_t iface_init(oa_iface_t *iface, oa_u32_t id, oa_u32_t version,
                       oa_u32_t kind, oa_u32_t binding, const void *ops,
                       void *ctx, oa_u64_t rights) {
    if (!iface || id == 0 || version == 0 || !ops) {
        return OA_EINVAL;
    }
    iface->id = id;
    iface->version = version;
    iface->kind = kind;
    iface->binding = binding;
    iface->ops = ops;
    iface->ctx = ctx;
    iface->rights = rights;
    return OA_OK;
}

int iface_valid(const oa_iface_t *iface) {
    return iface && iface->id != 0 && iface->version != 0 && iface->ops != 0;
}

void iface_drop(oa_iface_t *iface) {
    if (!iface) {
        return;
    }
    iface->id = 0;
    iface->version = 0;
    iface->kind = 0;
    iface->binding = 0;
    iface->ops = 0;
    iface->ctx = 0;
    iface->rights = 0;
}
