/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Microkernel user-mode runtime: arena-backed mem, no-block sync, clock RPC,
 * console log and fatal exit.
 */

#ifndef OA_RUNTIME_USER_H
#define OA_RUNTIME_USER_H

#include "runtime.h"

oa_status_t runtime_user_init(oa_runtime_t *rt, oa_runtime_table_t *table,
                              void *arena, oa_u64_t arena_size);

#endif
