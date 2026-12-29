/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OA_POWER_OPS_H
#define OA_POWER_OPS_H

#include "power.h"

typedef struct oa_power_ops {
    int (*init)(void);
    int (*poll)(void);
    int (*get_status)(power_status_t *out);
} oa_power_ops_t;

#endif /* OA_POWER_OPS_H */
