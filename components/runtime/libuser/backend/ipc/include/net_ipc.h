/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * net.v1 IPC wire protocol.  The client and net service share one 4 KiB SHM
 * page per client for raw Ethernet frames and info/stats arrays; scalar
 * operations (open/close/mac/link) travel in the IPC message words.
 */

#ifndef OA_NET_IPC_H
#define OA_NET_IPC_H

#define NET_IPC_MAGIC 0x4E455401UL
#define NET_IPC_VERSION 1UL
#define NET_IPC_NAME_MAX 16UL
#define NET_IPC_SHM_SIZE 4096UL
/* Keep clear of system/net's RP1 MMIO window at 0x48600000..0x48710000. */
#define NET_IPC_SHM_VA 0x48720000UL
#define NET_IPC_INFO_MAX 12U
#define NET_IPC_STATS_MAX 5U

#define NET_IPC_OP_OPEN 1
#define NET_IPC_OP_CLOSE 2
#define NET_IPC_OP_ATTACH 3
#define NET_IPC_OP_MAC 4
#define NET_IPC_OP_LINK 5
#define NET_IPC_OP_INFO 6
#define NET_IPC_OP_STATS 7
#define NET_IPC_OP_READ 8
#define NET_IPC_OP_WRITE 9

#define NET_IPC_INVALID (-22)
#define NET_IPC_NO_CLIENT (-2)
#define NET_IPC_NO_DEVICE (-6)
#define NET_IPC_NO_MEMORY (-12)

#endif /* OA_NET_IPC_H */
