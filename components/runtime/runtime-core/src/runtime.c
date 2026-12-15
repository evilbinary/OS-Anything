/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime.h"

static oa_runtime_t *g_runtime_default;

static oa_status_t runtime_get_iface(oa_runtime_t *rt, oa_u32_t id,
                                   oa_u32_t index, oa_iface_t *out) {
    if (!rt || !out) {
        return OA_EINVAL;
    }
    oa_runtime_table_t *table = (oa_runtime_table_t *)rt->ctx;
    if (!table) {
        return OA_ENOENT;
    }
    oa_u32_t seen = 0;
    for (oa_u32_t i = 0; i < table->count; i++) {
        if (table->ifaces[i].id != id) {
            continue;
        }
        if (seen == index) {
            *out = table->ifaces[i];
            return OA_OK;
        }
        seen++;
    }
    return OA_ENOENT;
}

static oa_u32_t runtime_count_iface(oa_runtime_t *rt, oa_u32_t id) {
    if (!rt || !rt->ctx) {
        return 0;
    }
    oa_runtime_table_t *table = (oa_runtime_table_t *)rt->ctx;
    oa_u32_t count = 0;
    for (oa_u32_t i = 0; i < table->count; i++) {
        if (table->ifaces[i].id == id) {
            count++;
        }
    }
    return count;
}

static const oa_runtime_ops_t g_runtime_core_ops = {
    .size = sizeof(oa_runtime_ops_t),
    .abi_version = 1,
    .get_iface = runtime_get_iface,
    .count_iface = runtime_count_iface,
};

oa_status_t runtime_init(oa_runtime_t *rt, oa_runtime_table_t *table) {
    if (!rt || !table) {
        return OA_EINVAL;
    }
    table->count = 0;
    for (oa_u32_t i = 0; i < OA_RUNTIME_MAX_IFACES; i++) {
        iface_drop(&table->ifaces[i]);
    }
    rt->ops = &g_runtime_core_ops;
    rt->ctx = table;
    rt->ifaces = 0;
    if (!g_runtime_default) {
        g_runtime_default = rt;
    }
    return OA_OK;
}

oa_status_t runtime_register_default(oa_runtime_t *rt) {
    if (!rt || !rt->ops) {
        return OA_EINVAL;
    }
    g_runtime_default = rt;
    return OA_OK;
}

oa_runtime_t *runtime_default(void) {
    return g_runtime_default;
}

oa_status_t runtime_add_iface(oa_runtime_t *rt, const oa_iface_t *iface) {
    if (!rt || !rt->ctx || !iface_valid(iface)) {
        return OA_EINVAL;
    }
    oa_runtime_table_t *table = (oa_runtime_table_t *)rt->ctx;
    if (table->count >= OA_RUNTIME_MAX_IFACES) {
        return OA_ENOMEM;
    }
    table->ifaces[table->count++] = *iface;
    if (iface->id < 64) {
        rt->ifaces |= 1ULL << iface->id;
    }
    return OA_OK;
}
