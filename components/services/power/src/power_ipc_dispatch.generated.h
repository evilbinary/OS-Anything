/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from power.ipc; do not edit.
 */

#ifndef OA_POWER_IPC_DISPATCH_GENERATED_H
#define OA_POWER_IPC_DISPATCH_GENERATED_H

static const power_ipc_op_t g_power_ipc_dispatch[] = {
    {POWER_IPC_OP_ATTACH, op_attach},
    {POWER_IPC_OP_INIT, op_init},
    {POWER_IPC_OP_POLL, op_poll},
    {POWER_IPC_OP_GET_STATUS, op_get_status},
};

#define POWER_IPC_DISPATCH_COUNT \
    (sizeof(g_power_ipc_dispatch) / sizeof(g_power_ipc_dispatch[0]))

#endif /* OA_POWER_IPC_DISPATCH_GENERATED_H */
