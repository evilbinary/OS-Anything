/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Internal bluetooth.v1 driver ops adapter (direct binding).
 */

#ifndef OA_BLUETOOTH_OPS_H
#define OA_BLUETOOTH_OPS_H

#include "bluetooth.h"

typedef struct oa_bluetooth_ops {
    int (*init)(void);
    int (*get_status)(bt_status_t *out);
    int (*command)(unsigned short opcode, const unsigned char *params,
                   unsigned int length, unsigned char *event,
                   unsigned int cap);
    int (*read_event)(unsigned char *event, unsigned int cap);
    int (*reset)(unsigned int enable);
} oa_bluetooth_ops_t;

#endif /* OA_BLUETOOTH_OPS_H */
