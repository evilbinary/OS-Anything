/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from fan.ipc; do not edit.
 */

#ifndef OA_FAN_IPC_DISPATCH_GENERATED_H
#define OA_FAN_IPC_DISPATCH_GENERATED_H

static const fan_ipc_op_t g_fan_ipc_dispatch[] = {
    {FAN_IPC_OP_OPEN, op_open},
    {FAN_IPC_OP_CLOSE, op_close},
    {FAN_IPC_OP_SET_LEVEL, op_set_level},
    {FAN_IPC_OP_GET_LEVEL, op_get_level},
    {FAN_IPC_OP_GET_TEMP, op_get_temp},
};

#define FAN_IPC_DISPATCH_COUNT \
    (sizeof(g_fan_ipc_dispatch) / sizeof(g_fan_ipc_dispatch[0]))

#endif /* OA_FAN_IPC_DISPATCH_GENERATED_H */
