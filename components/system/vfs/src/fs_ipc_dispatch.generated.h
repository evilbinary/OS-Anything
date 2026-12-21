/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from fs.ipc; do not edit.
 */

#ifndef OA_FS_IPC_DISPATCH_GENERATED_H
#define OA_FS_IPC_DISPATCH_GENERATED_H

static const fs_ipc_op_t g_fs_ipc_dispatch[] = {
    {FS_IPC_OP_OPEN, op_open},
    {FS_IPC_OP_READ, op_read},
    {FS_IPC_OP_WRITE, op_write},
    {FS_IPC_OP_LSEEK, op_lseek},
    {FS_IPC_OP_CLOSE, op_close},
    {FS_IPC_OP_STAT, op_stat},
    {FS_IPC_OP_READDIR, op_readdir},
    {FS_IPC_OP_MKDIR, op_mkdir},
    {FS_IPC_OP_UNLINK, op_unlink},
    {FS_IPC_OP_RMDIR, op_rmdir},
    {FS_IPC_OP_DUP, op_dup},
    {FS_IPC_OP_DUP2, op_dup2},
    {FS_IPC_OP_FTRUNCATE, op_ftruncate},
    {FS_IPC_OP_RENAME, op_rename},
    {FS_IPC_OP_BULK_ATTACH, op_bulk_attach},
    {FS_IPC_OP_BULK_WRITE, op_bulk_write},
    {FS_IPC_OP_BULK_READ, op_bulk_read},
    {FS_IPC_OP_BULK_INFO, op_bulk_info},
};

#define FS_IPC_DISPATCH_COUNT \
    (sizeof(g_fs_ipc_dispatch) / sizeof(g_fs_ipc_dispatch[0]))

#endif /* OA_FS_IPC_DISPATCH_GENERATED_H */
