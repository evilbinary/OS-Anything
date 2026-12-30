/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * block.v1 over microkernel IPC.
 *
 * Each client/service session shares one 16 KiB page per service process.
 * The client creates the page with mk_shm_create(), maps it locally and
 * transfers its SHM cap in the attach request.  Requests carry a service-local
 * device_id; each request moves at most 32 512-byte sectors (the USB xHCI
 * storage chunk) through the page and arguments travel in the IPC words.
 */

#ifndef OA_BLOCK_IPC_H
#define OA_BLOCK_IPC_H

#define BLOCK_IPC_MAGIC 0x424C4B01UL
#define BLOCK_IPC_VERSION 2UL

#define BLOCK_IPC_MAX_SECTORS 32UL
#define BLOCK_IPC_SHM_SIZE 16384UL

#define BLOCK_IPC_OP_ATTACH 1UL
#define BLOCK_IPC_OP_CAPACITY 2UL
#define BLOCK_IPC_OP_READ 3UL
#define BLOCK_IPC_OP_WRITE 4UL
#define BLOCK_IPC_OP_FLUSH 5UL

#define BLOCK_IPC_OK 0
#define BLOCK_IPC_NO_CLIENT (-2)
#define BLOCK_IPC_NO_MEMORY (-12)
#define BLOCK_IPC_INVALID (-22)
#define BLOCK_IPC_NO_DEVICE (-6)
/* Service answered attach but the media is not ready yet (capacity 0). */
#define BLOCK_IPC_NOT_READY (-115)

#endif
