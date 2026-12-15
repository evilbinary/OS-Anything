/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime_user.h"

typedef struct {
    unsigned char *base;
    oa_u64_t size;
    oa_u64_t used;
} runtime_user_arena_t;

struct oa_lock {
    volatile int locked;
};

static runtime_user_arena_t g_arena;
static runtime_user_config_t g_config;

static oa_u64_t user_align_up(oa_u64_t value, oa_u64_t align) {
    if (align < 2) {
        return value;
    }
    return (value + align - 1) & ~(align - 1);
}

static void user_zero(void *ptr, oa_u64_t len) {
    unsigned char *p = (unsigned char *)ptr;
    for (oa_u64_t i = 0; i < len; i++) {
        p[i] = 0;
    }
}

static oa_status_t user_alloc(void *ctx, oa_u64_t size, oa_u64_t align,
                              oa_u32_t flags, void **out) {
    (void)ctx;
    if (!out || size == 0) {
        return OA_EINVAL;
    }
    if (align == 0) {
        align = 8;
    }
    if ((align & (align - 1)) != 0) {
        return OA_EINVAL;
    }
    oa_u64_t start = user_align_up(g_arena.used, align);
    if (start > g_arena.size || size > g_arena.size - start) {
        return OA_ENOMEM;
    }
    void *ptr = g_arena.base + start;
    g_arena.used = start + size;
    if ((flags & OA_ALLOC_ZERO) != 0) {
        user_zero(ptr, size);
    }
    *out = ptr;
    return OA_OK;
}

static void user_free(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static void user_retain(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static void user_release(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static oa_status_t user_lock_create(void *ctx, oa_u32_t kind,
                                    oa_lock_t **out) {
    (void)ctx;
    if (!out || (kind != OA_LOCK_SPIN && kind != OA_LOCK_BLOCKING)) {
        return OA_EINVAL;
    }
    void *ptr = 0;
    oa_status_t rc = user_alloc(0, sizeof(oa_lock_t), 8,
                                OA_ALLOC_ZERO, &ptr);
    if (rc != OA_OK) {
        return rc;
    }
    *out = (oa_lock_t *)ptr;
    return OA_OK;
}

static void user_lock_destroy(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    (void)lock;
}

static oa_status_t user_lock_acquire(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    if (!lock) {
        return OA_EINVAL;
    }
    while (__atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE) != 0) {
    }
    return OA_OK;
}

static oa_status_t user_lock_try(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    if (!lock) {
        return OA_EINVAL;
    }
    if (__atomic_exchange_n(&lock->locked, 1, __ATOMIC_ACQUIRE) != 0) {
        return OA_EBUSY;
    }
    return OA_OK;
}

static void user_lock_release(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    if (lock) {
        __atomic_store_n(&lock->locked, 0, __ATOMIC_RELEASE);
    }
}

static oa_u64_t user_now_ns(void *ctx) {
    (void)ctx;
    if (!g_config.now_ns) {
        return 0;
    }
    return g_config.now_ns(g_config.time_ctx);
}

static void user_log(void *ctx, oa_u32_t level, const oa_u8_t *data,
                     oa_u64_t len) {
    (void)ctx;
    (void)level;
    if (g_config.log && data && len) {
        g_config.log(g_config.log_ctx, data, len);
    }
}

static void user_terminate(void *ctx, const oa_u8_t *msg, oa_u64_t len) {
    (void)ctx;
    if (g_config.terminate) {
        g_config.terminate(g_config.fatal_ctx, msg, len);
    }
    for (;;) {
    }
}

static const oa_mem_ops_t g_user_mem_ops = {
    .size = sizeof(oa_mem_ops_t),
    .alloc = user_alloc,
    .free = user_free,
    .retain = user_retain,
    .release = user_release,
};

static const oa_sync_ops_t g_user_sync_ops = {
    .size = sizeof(oa_sync_ops_t),
    .lock_create = user_lock_create,
    .lock_destroy = user_lock_destroy,
    .lock_acquire = user_lock_acquire,
    .lock_try = user_lock_try,
    .lock_release = user_lock_release,
};

static const oa_time_ops_t g_user_time_ops = {
    .size = sizeof(oa_time_ops_t),
    .now_ns = user_now_ns,
};

static const oa_log_ops_t g_user_log_ops = {
    .size = sizeof(oa_log_ops_t),
    .write = user_log,
};

static const oa_fatal_ops_t g_user_fatal_ops = {
    .size = sizeof(oa_fatal_ops_t),
    .terminate = user_terminate,
};

static oa_status_t user_add_iface(oa_runtime_t *rt, oa_u32_t id,
                                const void *ops) {
    oa_iface_t iface;
    oa_status_t rc = iface_init(&iface, id, 1, OA_IFACE_KIND_RUNTIME,
                              OA_BINDING_DIRECT, ops, 0,
                              OA_RIGHT_READ | OA_RIGHT_WRITE |
                                  OA_RIGHT_EXEC | OA_RIGHT_CONTROL);
    if (rc != OA_OK) {
        return rc;
    }
    return runtime_add_iface(rt, &iface);
}

oa_status_t runtime_user_init(oa_runtime_t *rt, oa_runtime_table_t *table,
                              const runtime_user_config_t *config) {
    if (!rt || !table || !config || !config->arena ||
        config->arena_size == 0) {
        return OA_EINVAL;
    }
    g_config = *config;
    g_arena.base = (unsigned char *)config->arena;
    g_arena.size = config->arena_size;
    g_arena.used = 0;

    oa_status_t rc = runtime_init(rt, table);
    if (rc != OA_OK) {
        return rc;
    }
    if ((rc = user_add_iface(rt, OA_IFACE_MEM, &g_user_mem_ops)) != OA_OK ||
        (rc = user_add_iface(rt, OA_IFACE_SYNC, &g_user_sync_ops)) != OA_OK) {
        return rc;
    }
    if (config->now_ns &&
        (rc = user_add_iface(rt, OA_IFACE_TIME, &g_user_time_ops)) != OA_OK) {
        return rc;
    }
    if (config->log &&
        (rc = user_add_iface(rt, OA_IFACE_LOG, &g_user_log_ops)) != OA_OK) {
        return rc;
    }
    if (config->terminate &&
        (rc = user_add_iface(rt, OA_IFACE_FATAL, &g_user_fatal_ops)) != OA_OK) {
        return rc;
    }
    return OA_OK;
}
