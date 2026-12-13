/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime.h"

static oa_runtime_t *g_runtime_default;

static oa_status_t runtime_get_cap(oa_runtime_t *rt, oa_u32_t id,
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
        if (table->caps[i].id != id) {
            continue;
        }
        if (seen == index) {
            *out = table->caps[i];
            return OA_OK;
        }
        seen++;
    }
    return OA_ENOENT;
}

static oa_u32_t runtime_count_cap(oa_runtime_t *rt, oa_u32_t id) {
    if (!rt || !rt->ctx) {
        return 0;
    }
    oa_runtime_table_t *table = (oa_runtime_table_t *)rt->ctx;
    oa_u32_t count = 0;
    for (oa_u32_t i = 0; i < table->count; i++) {
        if (table->caps[i].id == id) {
            count++;
        }
    }
    return count;
}

static const oa_runtime_ops_t g_runtime_core_ops = {
    .size = sizeof(oa_runtime_ops_t),
    .abi_version = 1,
    .get_cap = runtime_get_cap,
    .count_cap = runtime_count_cap,
};

oa_status_t runtime_init(oa_runtime_t *rt, oa_runtime_table_t *table) {
    if (!rt || !table) {
        return OA_EINVAL;
    }
    table->count = 0;
    for (oa_u32_t i = 0; i < OA_RUNTIME_MAX_CAPS; i++) {
        cap_drop(&table->caps[i]);
    }
    rt->ops = &g_runtime_core_ops;
    rt->ctx = table;
    rt->caps = 0;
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

oa_status_t runtime_add_cap(oa_runtime_t *rt, const oa_iface_t *cap) {
    if (!rt || !rt->ctx || !cap_valid(cap)) {
        return OA_EINVAL;
    }
    oa_runtime_table_t *table = (oa_runtime_table_t *)rt->ctx;
    if (table->count >= OA_RUNTIME_MAX_CAPS) {
        return OA_ENOMEM;
    }
    table->caps[table->count++] = *cap;
    if (cap->id < 64) {
        rt->caps |= 1ULL << cap->id;
    }
    return OA_OK;
}
