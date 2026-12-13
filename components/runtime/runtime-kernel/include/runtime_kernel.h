/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Kernel-mode runtime: pmm-backed mem, spin sync, timer time, serial log,
 * process/cpu identity and fatal halt.
 */

#ifndef OA_RUNTIME_KERNEL_H
#define OA_RUNTIME_KERNEL_H

#include "runtime.h"

oa_status_t runtime_kernel_init(oa_runtime_t *rt, oa_runtime_table_t *table);

#endif
