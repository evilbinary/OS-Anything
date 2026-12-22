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
    {FS_IPC_OP_CLONE_PROC, op_clone_proc},
    {FS_IPC_OP_FTRUNCATE, op_ftruncate},
    {FS_IPC_OP_RENAME_BEGIN, op_rename_begin},
    {FS_IPC_OP_RENAME_COMMIT, op_rename_commit},
    {FS_IPC_OP_SYMLINK_TARGET, op_symlink_target},
    {FS_IPC_OP_SYMLINK_CREATE, op_symlink_create},
    {FS_IPC_OP_LINK_OLD, op_link_old},
    {FS_IPC_OP_LINK_NEW, op_link_new},
    {FS_IPC_OP_READLINK, op_readlink},
    {FS_IPC_OP_LSTAT, op_lstat},
    {FS_IPC_OP_CHMOD, op_chmod},
    {FS_IPC_OP_FCHMOD, op_fchmod},
    {FS_IPC_OP_CHOWN, op_chown},
    {FS_IPC_OP_LCHOWN, op_lchown},
    {FS_IPC_OP_FCHOWN, op_fchown},
    {FS_IPC_OP_FSYNC, op_fsync},
    {FS_IPC_OP_BULK_ATTACH, op_bulk_attach},
    {FS_IPC_OP_BULK_WRITE, op_bulk_write},
    {FS_IPC_OP_BULK_READ, op_bulk_read},
    {FS_IPC_OP_BULK_INFO, op_bulk_info},
};

#define FS_IPC_DISPATCH_COUNT \
    (sizeof(g_fs_ipc_dispatch) / sizeof(g_fs_ipc_dispatch[0]))

#endif /* OA_FS_IPC_DISPATCH_GENERATED_H */
