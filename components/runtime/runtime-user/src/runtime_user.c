/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime_user.h"
#include "mk.h"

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
#define UA_MAX_ALLOCS 2048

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

static oa_u64_t user_task_id(void *ctx) {
    (void)ctx;
    long pid = mk_getpid();
    return pid > 0 ? (oa_u64_t)pid : 0;
}

static oa_u32_t user_cpu_id(void *ctx) {
    (void)ctx;
    long cpu = mk_getcpu();
    return cpu >= 0 && cpu < 0xffffffffL ? (oa_u32_t)cpu : 0;
}

static const oa_task_ops_t g_user_task_ops = {
    .size = sizeof(oa_task_ops_t),
    .task_id = user_task_id,
    .cpu_id = user_cpu_id,
};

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
    if ((rc = runtime_register_iface(rt, OA_IFACE_MEM, 1,
                                     &g_user_mem_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_SYNC, 1,
                                     &g_user_sync_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_TASK, 1,
                                     &g_user_task_ops)) != OA_OK) {
        return rc;
    }
    if (config->now_ns &&
        (rc = runtime_register_iface(rt, OA_IFACE_TIME, 1,
                                     &g_user_time_ops)) != OA_OK) {
        return rc;
    }
    if (config->log &&
        (rc = runtime_register_iface(rt, OA_IFACE_LOG, 1,
                                     &g_user_log_ops)) != OA_OK) {
        return rc;
    }
    if (config->terminate &&
        (rc = runtime_register_iface(rt, OA_IFACE_FATAL, 1,
                                     &g_user_fatal_ops)) != OA_OK) {
        return rc;
    }
    return OA_OK;
}

static long user_secure_call(unsigned long call, unsigned long info,
                             unsigned long a, unsigned long b,
                             unsigned long c, unsigned long *out) {
    return mk_syscall6(MK_SYS_SECURE_CALL, (long)call, (long)info, (long)a,
                       (long)b, (long)c, (long)(uintptr_t)out);
}

static long user_spin_delay_us(unsigned long microseconds) {
    return mk_syscall6(MK_SYS_SPIN_DELAY_US, (long)microseconds, 0, 0, 0, 0,
                       0);
}

static const oa_runtime_backend_t g_user_backend = {
    .size = sizeof(oa_runtime_backend_t),
    .console_puts = mk_console_puts,
    .console_write = mk_console_write,
    .console_write_async = mk_console_write_async,
    .monotonic_ms = mk_monotonic_ms,
    .clock_get = mk_clock_get,
    .clock_rpc = mk_clock_rpc,
    .sleep_ticks = mk_sleep_ticks,
    .sleep = mk_sleep,
    .yield = mk_yield,
    .getpid = mk_getpid,
    .getuid = mk_getuid,
    .cpu_count = mk_cpu_count,
    .task_info = mk_task_info,
    .set_affinity = mk_set_affinity,
    .smp_debug = mk_smp_debug,
    .reboot = mk_reboot,
    .kill = mk_kill,
    .kill_sig = mk_kill_sig,
    .spawn = mk_spawn,
    .spawn_user = mk_spawn_user,
    .exec_image = mk_exec_image,
    .exec_image_args = mk_exec_image_args,
    .exec_image_begin = mk_exec_image_begin,
    .exec_image_write = mk_exec_image_write,
    .exec_image_commit = mk_exec_image_commit,
    .exit = mk_exit,
    .mmap = mk_mmap,
    .munmap = mk_munmap,
    .map_device = mk_map_device,
    .map_noncache = mk_map_noncache,
    .map_phys = mk_map_phys,
    .phys = mk_phys,
    .dma_alloc = mk_dma_alloc,
    .unmap_phys = mk_unmap_phys,
    .cache_flush = mk_cache_flush,
    .ipc_call = mk_ipc_call,
    .ipc_send = mk_ipc_send,
    .ipc_recv = mk_ipc_recv,
    .ipc_try_recv = mk_ipc_try_recv,
    .ipc_reply = mk_ipc_reply,
    .ipc_bind_cap = mk_ipc_bind_cap,
    .cap_token = mk_cap_token,
    .cap_inspect = mk_cap_inspect,
    .cap_transfer = mk_cap_transfer,
    .cap_grant = mk_cap_grant,
    .cap_revoke = mk_cap_revoke,
    .cap_revoke_endpoint = mk_cap_revoke_endpoint,
    .cap_revoke_token = mk_cap_revoke_token,
    .endpoint_owner = mk_endpoint_owner,
    .shm_map = mk_shm_map,
    .shm_unmap = mk_shm_unmap,
    .shm_phys = mk_shm_phys,
    .irq_attach = mk_irq_attach,
    .wait = mk_wait,
    .secure_call = user_secure_call,
    .spin_delay_us = user_spin_delay_us,
};

#define RUNTIME_USER_DEFAULT_ARENA (1024UL * 1024UL)

static oa_runtime_t g_default_rt;
static oa_runtime_table_t g_default_caps;
static int g_default_ready;

static oa_u64_t user_default_now_ns(void *ctx) {
    (void)ctx;
    long ms = mk_monotonic_ms();
    return ms > 0 ? (oa_u64_t)(unsigned long)ms * 1000000ULL : 0;
}

static void user_default_log(void *ctx, const oa_u8_t *data, oa_u64_t len) {
    (void)ctx;
    if (data && len) {
        (void)mk_console_write_async((const char *)data, (unsigned long)len);
    }
}

static void user_default_terminate(void *ctx, const oa_u8_t *msg,
                                   oa_u64_t len) {
    (void)ctx;
    if (msg && len) {
        (void)mk_console_write_async((const char *)msg, (unsigned long)len);
    }
    mk_exit(1);
}

void runtime_bootstrap(void) {
    if (g_default_ready) {
        return;
    }
    g_default_ready = 1;
    long arena = mk_mmap(0, (long)RUNTIME_USER_DEFAULT_ARENA, 1 | 2, 0, -1, 0);
    if (arena <= 0) {
        return;
    }
    runtime_user_config_t config = {
        .arena = (void *)(unsigned long)arena,
        .arena_size = RUNTIME_USER_DEFAULT_ARENA,
        .log = user_default_log,
        .now_ns = user_default_now_ns,
        .terminate = user_default_terminate,
    };
    if (runtime_user_init(&g_default_rt, &g_default_caps, &config) == OA_OK) {
        (void)runtime_register_default(&g_default_rt);
    }
}

const oa_runtime_backend_t *runtime_backend_provider(void) {
    runtime_bootstrap();
    return &g_user_backend;
}
