/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * bluetooth.v1 IPC wire protocol.  Each client shares one 4 KiB page with the
 * bt service: status, HCI command parameters and event bytes are placed at
 * fixed offsets in that page.
 */

#ifndef OA_BLUETOOTH_IPC_H
#define OA_BLUETOOTH_IPC_H

#define BT_IPC_MAGIC 0x42540001UL
#define BT_IPC_VERSION 1UL
#define BT_IPC_SHM_SIZE 4096UL
#define BT_IPC_SHM_VA 0x48770000UL
#define BT_IPC_STATUS_OFFSET 0UL
#define BT_IPC_STATUS_MAX 256UL
#define BT_IPC_PARAMS_OFFSET 256UL
#define BT_IPC_PARAMS_MAX 256UL
#define BT_IPC_EVENT_OFFSET 768UL
#define BT_IPC_EVENT_MAX 512UL

#define BT_IPC_OP_ATTACH 1
#define BT_IPC_OP_INIT 2
#define BT_IPC_OP_GET_STATUS 3
#define BT_IPC_OP_COMMAND 4
#define BT_IPC_OP_READ_EVENT 5
#define BT_IPC_OP_RESET 6

#define BT_IPC_INVALID (-22)
#define BT_IPC_NO_CLIENT (-2)
#define BT_IPC_NO_DEVICE (-6)
#define BT_IPC_NO_MEMORY (-12)
#define BLUETOOTH_IPC_INVALID BT_IPC_INVALID
#define BLUETOOTH_IPC_NO_CLIENT BT_IPC_NO_CLIENT
#define BLUETOOTH_IPC_NO_DEVICE BT_IPC_NO_DEVICE
#define BLUETOOTH_IPC_NO_MEMORY BT_IPC_NO_MEMORY

#endif /* OA_BLUETOOTH_IPC_H */
