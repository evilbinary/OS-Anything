/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * power.v1 IPC wire protocol.  Each client shares one 4 KiB page with the
 * power service; the cached power_status_t snapshot is at offset 0.
 */

#ifndef OA_POWER_IPC_H
#define OA_POWER_IPC_H

#define POWER_IPC_MAGIC 0x50575201UL
#define POWER_IPC_VERSION 1UL
#define POWER_IPC_SHM_SIZE 4096UL
#define POWER_IPC_SHM_VA 0x48780000UL
#define POWER_IPC_STATUS_OFFSET 0UL
#define POWER_IPC_STATUS_MAX 512UL

#define POWER_IPC_OP_ATTACH 1
#define POWER_IPC_OP_INIT 2
#define POWER_IPC_OP_POLL 3
#define POWER_IPC_OP_GET_STATUS 4

#define POWER_IPC_INVALID (-22)
#define POWER_IPC_NO_CLIENT (-2)
#define POWER_IPC_NO_DEVICE (-6)
#define POWER_IPC_NO_MEMORY (-12)

#endif /* OA_POWER_IPC_H */
