/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from bluetooth.ipc; do not edit.
 */

#ifndef OA_BLUETOOTH_IPC_DISPATCH_GENERATED_H
#define OA_BLUETOOTH_IPC_DISPATCH_GENERATED_H

static const bluetooth_ipc_op_t g_bluetooth_ipc_dispatch[] = {
    {BT_IPC_OP_ATTACH, op_attach},
    {BT_IPC_OP_INIT, op_init},
    {BT_IPC_OP_GET_STATUS, op_get_status},
    {BT_IPC_OP_COMMAND, op_command},
    {BT_IPC_OP_READ_EVENT, op_read_event},
    {BT_IPC_OP_RESET, op_reset},
};

#define BLUETOOTH_IPC_DISPATCH_COUNT \
    (sizeof(g_bluetooth_ipc_dispatch) / sizeof(g_bluetooth_ipc_dispatch[0]))

#endif /* OA_BLUETOOTH_IPC_DISPATCH_GENERATED_H */
