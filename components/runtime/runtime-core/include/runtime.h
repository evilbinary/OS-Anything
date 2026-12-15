/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Runtime core: local iface lookup and runtime interface ops.
 */

#ifndef OA_RUNTIME_H
#define OA_RUNTIME_H

#include "iface.h"

#define OA_RUNTIME_MAX_IFACES 32

#define OA_IFACE_MEM 1
#define OA_IFACE_SYNC 2
#define OA_IFACE_TIME 3
#define OA_IFACE_LOG 4
#define OA_IFACE_SCHED 5
#define OA_IFACE_TASK 6
#define OA_IFACE_FATAL 7
#define OA_IFACE_MMIO 8
#define OA_IFACE_IRQ 9
#define OA_IFACE_DMA 10

#define OA_ALLOC_ZERO (1U << 0)

#define OA_LOCK_SPIN 1
#define OA_LOCK_BLOCKING 2

#define OA_LOG_DEBUG 0
#define OA_LOG_INFO 1
#define OA_LOG_WARN 2
#define OA_LOG_ERROR 3

typedef struct oa_runtime oa_runtime_t;
typedef struct oa_runtime_ops oa_runtime_ops_t;

typedef struct {
    oa_u32_t size;
    oa_status_t (*alloc)(void *ctx, oa_u64_t size, oa_u64_t align,
                         oa_u32_t flags, void **out);
    void (*free)(void *ctx, void *ptr);
    void (*retain)(void *ctx, void *ptr);
    void (*release)(void *ctx, void *ptr);
} oa_mem_ops_t;

typedef struct oa_lock oa_lock_t;

typedef struct {
    oa_u32_t size;
    oa_status_t (*lock_create)(void *ctx, oa_u32_t kind, oa_lock_t **out);
    void (*lock_destroy)(void *ctx, oa_lock_t *lock);
    oa_status_t (*lock_acquire)(void *ctx, oa_lock_t *lock);
    oa_status_t (*lock_try)(void *ctx, oa_lock_t *lock);
    void (*lock_release)(void *ctx, oa_lock_t *lock);
} oa_sync_ops_t;

typedef struct {
    oa_u32_t size;
    oa_u64_t (*now_ns)(void *ctx);
} oa_time_ops_t;

typedef struct {
    oa_u32_t size;
    void (*write)(void *ctx, oa_u32_t level,
                  const oa_u8_t *data, oa_u64_t len);
} oa_log_ops_t;

typedef struct {
    oa_u32_t size;
    void (*yield)(void *ctx);
    oa_status_t (*sleep_ns)(void *ctx, oa_u64_t ns);
} oa_sched_ops_t;

typedef struct {
    oa_u32_t size;
    oa_u64_t (*task_id)(void *ctx);
    oa_u32_t (*cpu_id)(void *ctx);
} oa_task_ops_t;

typedef struct {
    oa_u32_t size;
    void (*terminate)(void *ctx, const oa_u8_t *msg, oa_u64_t len);
} oa_fatal_ops_t;

struct oa_runtime_ops {
    oa_u32_t size;
    oa_u32_t abi_version;

    oa_status_t (*get_iface)(oa_runtime_t *rt, oa_u32_t id,
                          oa_u32_t index, oa_iface_t *out);
    oa_u32_t (*count_iface)(oa_runtime_t *rt, oa_u32_t id);
};

struct oa_runtime {
    const oa_runtime_ops_t *ops;
    void *ctx;
    oa_u64_t ifaces;
};

typedef struct {
    oa_u32_t count;
    oa_iface_t ifaces[OA_RUNTIME_MAX_IFACES];
} oa_runtime_table_t;

oa_status_t runtime_init(oa_runtime_t *rt, oa_runtime_table_t *table);
oa_status_t runtime_add_iface(oa_runtime_t *rt, const oa_iface_t *iface);
oa_status_t runtime_register_default(oa_runtime_t *rt);
oa_runtime_t *runtime_default(void);

#endif
