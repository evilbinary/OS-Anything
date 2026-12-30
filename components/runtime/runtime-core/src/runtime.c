/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "runtime.h"

static oa_runtime_t *g_runtime_default;

__attribute__((weak)) void runtime_bootstrap(void) {
}

__attribute__((weak)) const oa_runtime_backend_t *runtime_backend_provider(void) {
    return 0;
}

static const oa_runtime_backend_t *g_rt_backend;

static const oa_runtime_backend_t *rt_backend(void) {
    if (g_rt_backend) {
        return g_rt_backend;
    }
    if (!runtime_backend_provider) {
        return 0;
    }
    const oa_runtime_backend_t *backend = runtime_backend_provider();
    if (!backend || backend->size < sizeof(oa_runtime_backend_t)) {
        return 0;
    }
    g_rt_backend = backend;
    return g_rt_backend;
}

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
    if (!g_runtime_default && runtime_bootstrap) {
        runtime_bootstrap();
    }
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

oa_status_t runtime_register_iface(oa_runtime_t *rt, oa_u32_t id,
                                   oa_u32_t version, const void *ops) {
    oa_iface_t iface;
    if (!rt || !ops) {
        return OA_EINVAL;
    }
    oa_status_t rc = iface_init(&iface, id, version, OA_IFACE_KIND_RUNTIME,
                                OA_BINDING_DIRECT, ops, 0,
                                OA_RIGHT_READ | OA_RIGHT_WRITE |
                                    OA_RIGHT_EXEC | OA_RIGHT_CONTROL);
    if (rc != OA_OK) {
        return rc;
    }
    return runtime_add_iface(rt, &iface);
}

#define RT_LONG(field, params, args)                                      \
    long rt_##field params {                                              \
        const oa_runtime_backend_t *rt_b = rt_backend();                  \
        if (!rt_b || !rt_b->field) {                                      \
            return OA_ENOTSUP;                                            \
        }                                                                 \
        return rt_b->field args;                                          \
    }

#define RT_UNSIGNED(field, params, args)                                  \
    unsigned long rt_##field params {                                     \
        const oa_runtime_backend_t *rt_b = rt_backend();                  \
        if (!rt_b || !rt_b->field) {                                      \
            return 0;                                                     \
        }                                                                 \
        return rt_b->field args;                                          \
    }

#define RT_VOID(field, params, args)                                      \
    void rt_##field params {                                              \
        const oa_runtime_backend_t *rt_b = rt_backend();                  \
        if (rt_b && rt_b->field) {                                        \
            rt_b->field args;                                             \
        }                                                                 \
    }

RT_LONG(console_puts, (const char *text), (text))
RT_LONG(console_write, (const char *text, unsigned long len), (text, len))
RT_LONG(console_write_async, (const char *text, unsigned long len),
        (text, len))
RT_LONG(monotonic_ms, (void), ())
RT_LONG(clock_get, (void), ())
RT_LONG(clock_rpc, (unsigned long op, unsigned long arg), (op, arg))
RT_LONG(sleep_ticks, (unsigned long ticks), (ticks))
RT_VOID(sleep, (unsigned long ms), (ms))
RT_VOID(yield, (void), ())
RT_LONG(getpid, (void), ())
RT_LONG(getuid, (void), ())
RT_LONG(cpu_count, (void), ())
RT_LONG(task_info, (char *buf, unsigned long len), (buf, len))
RT_LONG(set_affinity, (int pid, int cpu), (pid, cpu))
RT_LONG(smp_debug, (int which), (which))
RT_LONG(reboot, (void), ())
RT_LONG(kill, (int pid), (pid))
RT_LONG(kill_sig, (int pid, int sig), (pid, sig))
RT_LONG(spawn, (const char *name), (name))
RT_LONG(spawn_user, (const char *name, long uid), (name, uid))
RT_LONG(exec_image, (const void *elf, unsigned long size, const char *name),
        (elf, size, name))
RT_LONG(exec_image_args,
        (const void *elf, unsigned long size, const char *name,
         char *const argv[]),
        (elf, size, name, argv))
RT_LONG(exec_image_begin, (unsigned long max_size, const char *name),
        (max_size, name))
RT_LONG(exec_image_write, (const void *data, unsigned long len), (data, len))
RT_LONG(exec_image_commit, (void), ())
void rt_exit(int code) {
    const oa_runtime_backend_t *rt_b = rt_backend();
    if (rt_b && rt_b->exit) {
        rt_b->exit(code);
    }
    for (;;) {
    }
}
RT_LONG(mmap,
        (long addr, long len, long prot, long flags, long fd, long off),
        (addr, len, prot, flags, fd, off))
RT_LONG(munmap, (long addr, long len), (addr, len))
RT_LONG(map_device, (unsigned long pa, unsigned long size), (pa, size))
RT_LONG(map_noncache, (unsigned long pa, unsigned long size), (pa, size))
RT_LONG(map_phys, (unsigned long pa, unsigned long size), (pa, size))
RT_LONG(phys, (const void *va), (va))
RT_LONG(dma_alloc, (unsigned long size, unsigned long align), (size, align))
RT_LONG(unmap_phys, (unsigned long va, unsigned long size), (va, size))
RT_LONG(cache_flush, (unsigned long va, unsigned long size), (va, size))
RT_LONG(ipc_call, (int ep, oa_ipc_msg_t *msg), (ep, msg))
RT_LONG(ipc_send, (int ep, oa_ipc_msg_t *msg), (ep, msg))
RT_LONG(ipc_recv, (int ep, oa_ipc_msg_t *msg), (ep, msg))
RT_LONG(ipc_try_recv, (int ep, oa_ipc_msg_t *msg), (ep, msg))
RT_LONG(ipc_reply, (oa_ipc_msg_t *msg), (msg))
RT_VOID(ipc_bind_cap, (int ep, unsigned int cap), (ep, cap))
RT_LONG(cap_token, (unsigned int kind, unsigned int object), (kind, object))
RT_LONG(cap_inspect,
        (unsigned int token, unsigned int *kind, unsigned int *object,
         unsigned int *rights),
        (token, kind, object, rights))
RT_LONG(cap_transfer,
        (int target_pid, unsigned int token, unsigned int rights),
        (target_pid, token, rights))
RT_LONG(cap_grant, (int target_pid, int ep, unsigned int rights),
        (target_pid, ep, rights))
RT_LONG(cap_revoke, (int target_pid, int ep), (target_pid, ep))
RT_LONG(cap_revoke_endpoint, (int ep), (ep))
RT_LONG(cap_revoke_token, (unsigned int token), (token))
RT_LONG(endpoint_owner, (int ep), (ep))
RT_LONG(shm_map, (long id, unsigned long va, unsigned int prot), (id, va, prot))
RT_LONG(shm_unmap, (long id, unsigned long va), (id, va))
RT_LONG(shm_phys, (long id), (id))
RT_LONG(irq_attach, (unsigned int role, unsigned long event_bit),
        (role, event_bit))
RT_UNSIGNED(wait, (unsigned long mask), (mask))
RT_LONG(secure_call,
        (unsigned long call, unsigned long info, unsigned long a,
         unsigned long b, unsigned long c, unsigned long *out),
        (call, info, a, b, c, out))
RT_LONG(spin_delay_us, (unsigned long microseconds), (microseconds))
