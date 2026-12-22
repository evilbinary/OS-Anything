/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime_user.h"

/* Small free-list/Bitmap allocator over a static EL0 arena.  The VFS keeps
 * per-open OFD records in its runtime-user arena; a bump-only allocator with
 * a no-op free leaks one record per open until the arena fills, after which
 * every open/read fails with -ENOSPC and the desktop stops working.  Use
 * 16-byte granules plus a compact allocation table so freed OFDs (and page
 * cache pages) are actually reusable. */
#define UA_GRANULE 16UL
#define UA_MAX_BYTES (2UL * 1024UL * 1024UL)
#define UA_MAX_GRANULES (UA_MAX_BYTES / UA_GRANULE)
#define UA_BITMAP_BYTES (UA_MAX_GRANULES / 8UL)
#define UA_MAX_ALLOCS 1024

typedef struct {
    unsigned char *base;
    oa_u64_t size;
    oa_u64_t used;
} runtime_user_arena_t;

typedef struct {
    unsigned long ptr;
    unsigned long size;
} runtime_user_alloc_t;

struct oa_lock {
    volatile int locked;
};

static runtime_user_arena_t g_arena;
static runtime_user_config_t g_config;
static unsigned char g_alloc_bits[UA_BITMAP_BYTES];
static runtime_user_alloc_t g_allocs[UA_MAX_ALLOCS];
static unsigned long g_granules;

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

static int user_bit_used(unsigned long granule) {
    return (g_alloc_bits[granule >> 3] >> (granule & 7)) & 1;
}

static void user_bit_set(unsigned long granule) {
    g_alloc_bits[granule >> 3] |= (unsigned char)(1u << (granule & 7));
}

static void user_bit_clear(unsigned long granule) {
    g_alloc_bits[granule >> 3] &= (unsigned char)~(1u << (granule & 7));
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
    if (align < UA_GRANULE) {
        align = UA_GRANULE;
    }
    oa_u64_t need = (size + UA_GRANULE - 1) & ~(oa_u64_t)(UA_GRANULE - 1);
    unsigned long count = (unsigned long)(need / UA_GRANULE);
    unsigned long align_granules = (unsigned long)(align / UA_GRANULE);
    if (align_granules == 0) {
        align_granules = 1;
    }
    if (count == 0 || count > g_granules) {
        return OA_ENOMEM;
    }
    for (unsigned long g = 0; g + count <= g_granules;) {
        unsigned long rem = g % align_granules;
        if (rem != 0) {
            g += align_granules - rem;
            continue;
        }
        unsigned long run = 0;
        while (run < count && g + run < g_granules &&
               !user_bit_used(g + run)) {
            run++;
        }
        if (run == count) {
            int slot = -1;
            for (int i = 0; i < UA_MAX_ALLOCS; i++) {
                if (g_allocs[i].ptr == 0) {
                    slot = i;
                    break;
                }
            }
            if (slot < 0) {
                return OA_ENOMEM;
            }
            for (unsigned long i = 0; i < count; i++) {
                user_bit_set(g + i);
            }
            void *ptr = g_arena.base + g * UA_GRANULE;
            g_allocs[slot].ptr = (unsigned long)ptr;
            g_allocs[slot].size = need;
            g_arena.used += need;
            if ((flags & OA_ALLOC_ZERO) != 0) {
                user_zero(ptr, size);
            }
            *out = ptr;
            return OA_OK;
        }
        g += run + 1;
    }
    return OA_ENOMEM;
}

static void user_free(void *ctx, void *ptr) {
    (void)ctx;
    if (!ptr || !g_arena.base) {
        return;
    }
    unsigned long addr = (unsigned long)ptr;
    if (addr < (unsigned long)g_arena.base ||
        addr >= (unsigned long)g_arena.base + g_arena.size) {
        return;
    }
    for (int i = 0; i < UA_MAX_ALLOCS; i++) {
        if (g_allocs[i].ptr != addr) {
            continue;
        }
        unsigned long size = g_allocs[i].size;
        g_allocs[i].ptr = 0;
        g_allocs[i].size = 0;
        g_arena.used = g_arena.used >= size ? g_arena.used - size : 0;
        unsigned long first =
            (unsigned long)(addr - (unsigned long)g_arena.base) / UA_GRANULE;
        unsigned long count = size / UA_GRANULE;
        for (unsigned long g = first; g < first + count && g < g_granules;
             g++) {
            user_bit_clear(g);
        }
        return;
    }
}

static void user_retain(void *ctx, void *ptr) {
    (void)ctx;
    (void)ptr;
}

static void user_release(void *ctx, void *ptr) {
    user_free(ctx, ptr);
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
    unsigned long raw = (unsigned long)config->arena;
    unsigned long base = (raw + 4095UL) & ~4095UL;
    if (base < raw || base - raw >= config->arena_size) {
        return OA_EINVAL;
    }
    oa_u64_t size = config->arena_size - (base - raw);
    size &= ~(oa_u64_t)(UA_GRANULE - 1);
    if (size > UA_MAX_BYTES) {
        size = UA_MAX_BYTES;
    }
    g_arena.base = (unsigned char *)base;
    g_arena.size = size;
    g_arena.used = 0;
    g_granules = (unsigned long)(size / UA_GRANULE);
    user_zero(g_alloc_bits, sizeof(g_alloc_bits));
    user_zero(g_allocs, sizeof(g_allocs));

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
