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
#define FS_IPC_PATH_MAX 40
#define FS_IPC_MAX_PATH 64

#define FS_IPC_OP_OPEN 1
#define FS_IPC_OP_READ 2
#define FS_IPC_OP_WRITE 3
#define FS_IPC_OP_LSEEK 4
#define FS_IPC_OP_CLOSE 5
#define FS_IPC_OP_STAT 6
#define FS_IPC_OP_READDIR 7
#define FS_IPC_OP_MKDIR 8
#define FS_IPC_OP_UNLINK 9

#define FS_RIGHT_READ (1U << 0)
#define FS_RIGHT_WRITE (1U << 1)
#define FS_RIGHT_META (1U << 2)
#define FS_RIGHT_ALL (FS_RIGHT_READ | FS_RIGHT_WRITE | FS_RIGHT_META)

#endif
