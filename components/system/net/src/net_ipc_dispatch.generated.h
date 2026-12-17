/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from net.ipc; do not edit.
 */

#ifndef OA_NET_IPC_DISPATCH_GENERATED_H
#define OA_NET_IPC_DISPATCH_GENERATED_H

static const net_ipc_op_t g_net_ipc_dispatch[] = {
    {NET_IPC_OP_OPEN, op_open},
    {NET_IPC_OP_CLOSE, op_close},
    {NET_IPC_OP_ATTACH, op_attach},
    {NET_IPC_OP_MAC, op_mac},
    {NET_IPC_OP_LINK, op_link},
    {NET_IPC_OP_INFO, op_info},
    {NET_IPC_OP_STATS, op_stats},
    {NET_IPC_OP_READ, op_read},
    {NET_IPC_OP_WRITE, op_write},
};

#define NET_IPC_DISPATCH_COUNT \
    (sizeof(g_net_ipc_dispatch) / sizeof(g_net_ipc_dispatch[0]))

#endif /* OA_NET_IPC_DISPATCH_GENERATED_H */
