/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from block.ipc; do not edit.
 */

#ifndef OA_BLOCK_IPC_DISPATCH_GENERATED_H
#define OA_BLOCK_IPC_DISPATCH_GENERATED_H

static const block_ipc_op_t g_block_ipc_dispatch[] = {
    {BLOCK_IPC_OP_ATTACH, op_attach},
    {BLOCK_IPC_OP_CAPACITY, op_capacity},
    {BLOCK_IPC_OP_READ, op_read},
    {BLOCK_IPC_OP_WRITE, op_write},
    {BLOCK_IPC_OP_FLUSH, op_flush},
};

#define BLOCK_IPC_DISPATCH_COUNT \
    (sizeof(g_block_ipc_dispatch) / sizeof(g_block_ipc_dispatch[0]))

#endif /* OA_BLOCK_IPC_DISPATCH_GENERATED_H */
