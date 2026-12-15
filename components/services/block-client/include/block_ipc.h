/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * block.v1 over microkernel IPC.
 *
 * The client and the EL0 block service share one 4 KiB page.  The client
 * creates the page with mk_shm_create(), maps it locally and transfers its
 * SHM cap in the attach request.  Each request moves at most eight 512-byte
 * sectors through the page; arguments travel in the IPC message words.
 */

#ifndef OA_BLOCK_IPC_H
#define OA_BLOCK_IPC_H

#define BLOCK_IPC_LABEL 0x424C4B31UL /* "BLK1" */
#define BLOCK_IPC_MAGIC 0x424C4B01UL
#define BLOCK_IPC_VERSION 1UL

#define BLOCK_IPC_MAX_SECTORS 8UL
#define BLOCK_IPC_SHM_SIZE 4096UL
#define BLOCK_IPC_SHM_VA 0x48700000UL

#define BLOCK_OP_ATTACH 1UL
#define BLOCK_OP_CAPACITY 2UL
#define BLOCK_OP_READ 3UL
#define BLOCK_OP_WRITE 4UL
#define BLOCK_OP_FLUSH 5UL

#define BLOCK_IPC_OK 0
#define BLOCK_IPC_NO_CLIENT (-2)
#define BLOCK_IPC_NO_MEMORY (-12)
#define BLOCK_IPC_INVALID (-22)
#define BLOCK_IPC_NO_DEVICE (-6)

#endif
