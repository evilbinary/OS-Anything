/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Microkernel user-mode runtime ifaceabilities.  Runtime-user only provides
 * mem/sync/time/log/fatal caps; syscall/IPC/client stubs live in libuser.
 */

#ifndef OA_RUNTIME_USER_H
#define OA_RUNTIME_USER_H

#include "runtime.h"

typedef struct {
    void *arena;
    oa_u64_t arena_size;

    void (*log)(void *ctx, const oa_u8_t *data, oa_u64_t len);
    void *log_ctx;

    oa_u64_t (*now_ns)(void *ctx);
    void *time_ctx;

    void (*terminate)(void *ctx, const oa_u8_t *msg, oa_u64_t len);
    void *fatal_ctx;
} runtime_user_config_t;

oa_status_t runtime_user_init(oa_runtime_t *rt, oa_runtime_table_t *table,
                              const runtime_user_config_t *config);

#endif
