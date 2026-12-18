/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Internal fan driver ops adapter.  This is a C-level implementation detail,
 * not a public YAML interface.
 */

#ifndef OA_FAN_OPS_H
#define OA_FAN_OPS_H

#include "fan.h"

typedef struct oa_fan_ops {
    int (*init)(int instance);
    int (*set_level)(int instance, unsigned int level);
    int (*get_level)(int instance, unsigned int *level);
    int (*temp)(int instance, int *milli_celsius);
} oa_fan_ops_t;

#endif /* OA_FAN_OPS_H */
