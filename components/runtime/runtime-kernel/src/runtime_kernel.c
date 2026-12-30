/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime_kernel.h"
#include "cpu.h"
#include "pmm.h"
#include "process.h"
#include "serial.h"
#include "spinlock.h"
#include "string.h"
#include "timer.h"

#define RUNTIME_KERNEL_LOCKS 16

struct oa_lock {
    spinlock_t spin;
};

typedef struct {
    int used;
    struct oa_lock lock;
} runtime_kernel_lock_t;

static runtime_kernel_lock_t g_locks[RUNTIME_KERNEL_LOCKS];

static oa_status_t kernel_alloc(void *ctx, oa_u64_t size, oa_u64_t align,
                                oa_u32_t flags, void **out) {
    (void)ctx;
    if (!out || size == 0) {
        return OA_EINVAL;
    }
    unsigned long page_size = pmm_page_size();
    if (align == 0) {
        align = 8;
    }
    if ((align & (align - 1)) != 0 || align > page_size ||
        size > page_size) {
        return OA_ENOTSUP;
    }
    void *page = pmm_alloc();
    if (!page) {
        return OA_ENOMEM;
    }
    if ((flags & OA_ALLOC_ZERO) != 0) {
        memset(page, 0, (unsigned long)size);
    }
    *out = page;
    return OA_OK;
}

static void kernel_free(void *ctx, void *ptr) {
    (void)ctx;
    if (ptr) {
        pmm_free(ptr);
    }
}

static void kernel_retain(void *ctx, void *ptr) {
    (void)ctx;
    if (ptr) {
        pmm_retain_page((unsigned long)ptr);
    }
}

static void kernel_release(void *ctx, void *ptr) {
    (void)ctx;
    if (ptr) {
        pmm_release_page((unsigned long)ptr);
    }
}

static oa_status_t kernel_lock_create(void *ctx, oa_u32_t kind,
                                      oa_lock_t **out) {
    (void)ctx;
    if (!out || kind != OA_LOCK_SPIN) {
        return OA_ENOTSUP;
    }
    for (int i = 0; i < RUNTIME_KERNEL_LOCKS; i++) {
        if (!g_locks[i].used) {
            g_locks[i].used = 1;
            g_locks[i].lock.spin.locked = 0;
            *out = &g_locks[i].lock;
            return OA_OK;
        }
    }
    return OA_ENOMEM;
}

static void kernel_lock_destroy(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    if (!lock) {
        return;
    }
    for (int i = 0; i < RUNTIME_KERNEL_LOCKS; i++) {
        if (&g_locks[i].lock == lock) {
            g_locks[i].used = 0;
            return;
        }
    }
}

static oa_status_t kernel_lock_acquire(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    if (!lock) {
        return OA_EINVAL;
    }
    spin_lock(&lock->spin);
    return OA_OK;
}

static oa_status_t kernel_lock_try(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    (void)lock;
    return OA_ENOTSUP;
}

static void kernel_lock_release(void *ctx, oa_lock_t *lock) {
    (void)ctx;
    if (lock) {
        spin_unlock(&lock->spin);
    }
}

static oa_u64_t kernel_now_ns(void *ctx) {
    (void)ctx;
    unsigned long long ticks = timer_ticks();
    unsigned int freq = timer_freq();
    if (freq == 0) {
        return 0;
    }
    return (ticks / freq) * 1000000000ULL +
           ((ticks % freq) * 1000000000ULL) / freq;
}

static void kernel_log(void *ctx, oa_u32_t level, const oa_u8_t *data,
                       oa_u64_t len) {
    (void)ctx;
    (void)level;
    if (!data) {
        return;
    }
    serial_write((const char *)data, (unsigned long)len);
}

static void kernel_terminate(void *ctx, const oa_u8_t *msg, oa_u64_t len) {
    (void)ctx;
    if (msg) {
        serial_write((const char *)msg, (unsigned long)len);
    }
    cpu_halt();
}

static oa_u64_t kernel_task_id(void *ctx) {
    (void)ctx;
    return (oa_u64_t)process_current();
}

static oa_u32_t kernel_cpu_id(void *ctx) {
    (void)ctx;
    return cpu_id();
}

static const oa_mem_ops_t g_kernel_mem_ops = {
    .size = sizeof(oa_mem_ops_t),
    .alloc = kernel_alloc,
    .free = kernel_free,
    .retain = kernel_retain,
    .release = kernel_release,
};

static const oa_sync_ops_t g_kernel_sync_ops = {
    .size = sizeof(oa_sync_ops_t),
    .lock_create = kernel_lock_create,
    .lock_destroy = kernel_lock_destroy,
    .lock_acquire = kernel_lock_acquire,
    .lock_try = kernel_lock_try,
    .lock_release = kernel_lock_release,
};

static const oa_time_ops_t g_kernel_time_ops = {
    .size = sizeof(oa_time_ops_t),
    .now_ns = kernel_now_ns,
};

static const oa_log_ops_t g_kernel_log_ops = {
    .size = sizeof(oa_log_ops_t),
    .write = kernel_log,
};

static const oa_task_ops_t g_kernel_task_ops = {
    .size = sizeof(oa_task_ops_t),
    .task_id = kernel_task_id,
    .cpu_id = kernel_cpu_id,
};

static const oa_fatal_ops_t g_kernel_fatal_ops = {
    .size = sizeof(oa_fatal_ops_t),
    .terminate = kernel_terminate,
};

static long kernel_console_write(const char *text, unsigned long len) {
    if (text && len) {
        serial_write(text, len);
    }
    return (long)len;
}

static long kernel_console_puts(const char *text) {
    unsigned long len = 0;
    if (text) {
        while (text[len]) {
            len++;
        }
        serial_write(text, len);
    }
    return (long)len;
}

static long kernel_monotonic_ms(void) {
    unsigned int freq = timer_freq();
    if (freq == 0) {
        return 0;
    }
    return (long)((timer_ticks() * 1000ULL) / freq);
}

static long kernel_phys(const void *va) {
    return (long)(unsigned long)va;
}

static long kernel_map_identity(unsigned long pa, unsigned long size) {
    if (pa == 0 || size == 0) {
        return OA_EINVAL;
    }
    return (long)pa;
}

static long kernel_unmap_phys(unsigned long va, unsigned long size) {
    (void)va;
    (void)size;
    return 0;
}

static long kernel_dma_alloc(unsigned long size, unsigned long align) {
    if (size == 0) {
        return OA_EINVAL;
    }
    unsigned long page = pmm_page_size();
    if (page == 0) {
        page = 4096UL;
    }
    if (align == 0) {
        align = page;
    }
    if ((align & (align - 1UL)) != 0) {
        return OA_EINVAL;
    }
    unsigned long pages = (size + page - 1UL) / page;
    unsigned long align_pages = (align + page - 1UL) / page;
    if (align_pages == 0) {
        align_pages = 1;
    }
    void *mem = pmm_alloc_contiguous_aligned(pages, align_pages);
    if (!mem) {
        return OA_ENOMEM;
    }
    memset(mem, 0, pages * page);
    return (long)(unsigned long)mem;
}

static long kernel_cache_flush(unsigned long va, unsigned long size) {
    if (va == 0 || size == 0) {
        return OA_EINVAL;
    }
    cpu_cache_clean_range(va, va + size);
    cpu_cache_invalidate_range(va, va + size);
    cpu_barrier();
    return 0;
}

static void kernel_delay_us(unsigned long microseconds) {
    unsigned long long freq = cpu_counter_freq();
    if (freq == 0) {
        for (volatile unsigned long i = 0; i < microseconds * 16UL; i++) {
        }
        return;
    }
    unsigned long long ticks =
        (freq * (unsigned long long)microseconds + 999999ULL) / 1000000ULL;
    unsigned long long start = cpu_counter_read();
    while ((unsigned long long)(cpu_counter_read() - start) < ticks) {
        cpu_barrier();
    }
}

static long kernel_sleep_ticks(unsigned long ticks) {
    if (ticks == 0) {
        return 0;
    }
    kernel_delay_us(ticks * 1000UL);
    return 0;
}

static long kernel_spin_delay_us(unsigned long microseconds) {
    kernel_delay_us(microseconds);
    return 0;
}

static long kernel_secure_call(unsigned long call, unsigned long info,
                               unsigned long a, unsigned long b,
                               unsigned long c, unsigned long *out) {
    (void)call;
    (void)info;
    (void)a;
    (void)b;
    (void)c;
    (void)out;
    return OA_ENOTSUP;
}

static const oa_runtime_backend_t g_kernel_backend = {
    .size = sizeof(oa_runtime_backend_t),
    .console_puts = kernel_console_puts,
    .console_write = kernel_console_write,
    .console_write_async = kernel_console_write,
    .monotonic_ms = kernel_monotonic_ms,
    .clock_get = kernel_monotonic_ms,
    .sleep_ticks = kernel_sleep_ticks,
    .phys = kernel_phys,
    .map_device = kernel_map_identity,
    .map_noncache = kernel_map_identity,
    .map_phys = kernel_map_identity,
    .dma_alloc = kernel_dma_alloc,
    .unmap_phys = kernel_unmap_phys,
    .cache_flush = kernel_cache_flush,
    .secure_call = kernel_secure_call,
    .spin_delay_us = kernel_spin_delay_us,
};

const oa_runtime_backend_t *runtime_backend_provider(void) {
    return &g_kernel_backend;
}

void runtime_bootstrap(void) {
    /* Kernel runtime is initialized explicitly by runtime_kernel_init(). */
}

oa_status_t runtime_kernel_init(oa_runtime_t *rt, oa_runtime_table_t *table) {
    if (!rt || !table) {
        return OA_EINVAL;
    }
    for (int i = 0; i < RUNTIME_KERNEL_LOCKS; i++) {
        g_locks[i].used = 0;
        g_locks[i].lock.spin.locked = 0;
    }

    oa_status_t rc = runtime_init(rt, table);
    if (rc != OA_OK) {
        return rc;
    }
    if ((rc = runtime_register_iface(rt, OA_IFACE_MEM, 1,
                                     &g_kernel_mem_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_SYNC, 1,
                                     &g_kernel_sync_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_TIME, 1,
                                     &g_kernel_time_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_LOG, 1,
                                     &g_kernel_log_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_TASK, 1,
                                     &g_kernel_task_ops)) != OA_OK ||
        (rc = runtime_register_iface(rt, OA_IFACE_FATAL, 1,
                                     &g_kernel_fatal_ops)) != OA_OK) {
        return rc;
    }
    return OA_OK;
}
