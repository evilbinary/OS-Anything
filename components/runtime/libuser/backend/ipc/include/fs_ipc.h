/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * fs.v1 IPC wire protocol.  This is a binding detail; the fs.v1 ABI is the
 * function-call API in fs.h.
 */

#ifndef OA_FS_IPC_H
#define OA_FS_IPC_H

#include "fs.h"

#define FS_IPC_READ_CHUNK 40
#define FS_IPC_WRITE_CHUNK 32
#define FS_IPC_PATH_MAX 72
#define FS_IPC_MAX_PATH 96

#define FS_IPC_OP_OPEN 1
#define FS_IPC_OP_READ 2
#define FS_IPC_OP_WRITE 3
#define FS_IPC_OP_LSEEK 4
#define FS_IPC_OP_CLOSE 5
#define FS_IPC_OP_STAT 6
#define FS_IPC_OP_READDIR 7
#define FS_IPC_OP_MKDIR 8
#define FS_IPC_OP_UNLINK 9
#define FS_IPC_OP_BULK_ATTACH 10
#define FS_IPC_OP_BULK_WRITE 11
#define FS_IPC_OP_BULK_READ 12
#define FS_IPC_OP_BULK_INFO 13
#define FS_IPC_OP_RMDIR 14
#define FS_IPC_OP_DUP 15
#define FS_IPC_OP_DUP2 16
#define FS_IPC_OP_FTRUNCATE 17
#define FS_IPC_OP_RENAME 18
#define FS_IPC_OP_RENAME_BEGIN 18
#define FS_IPC_OP_RENAME_COMMIT 19
#define FS_IPC_OP_SYMLINK_TARGET 20
#define FS_IPC_OP_SYMLINK_CREATE 21
#define FS_IPC_OP_LINK_OLD 22
#define FS_IPC_OP_LINK_NEW 23
#define FS_IPC_OP_READLINK 24
#define FS_IPC_OP_LSTAT 25
#define FS_IPC_OP_CHMOD 26
#define FS_IPC_OP_FCHMOD 27
#define FS_IPC_OP_CHOWN 28
#define FS_IPC_OP_LCHOWN 29
#define FS_IPC_OP_FCHOWN 30
#define FS_IPC_OP_FSYNC 31
#define FS_IPC_OP_CLONE_PROC 32

#define FS_IPC_BULK_MAGIC 0x4653424BUL
#define FS_IPC_BULK_VERSION 1UL
#define FS_IPC_BULK_SHM_SIZE 65536UL
/* Keep clear of system/net and block client SHM windows. */
#define FS_IPC_BULK_SHM_VA 0x48740000UL

#define FS_RIGHT_READ (1U << 0)
#define FS_RIGHT_WRITE (1U << 1)
#define FS_RIGHT_META (1U << 2)
#define FS_RIGHT_ALL (FS_RIGHT_READ | FS_RIGHT_WRITE | FS_RIGHT_META)

long fs_ipc_clone_proc(int parent_pid);

#endif
