/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal scalar IPC protocol for the EL0 WLAN service endpoint.  The
 * wlan.v1 function-call API remains the source ABI; this endpoint gives
 * other processes a lightweight status/scan/AP lookup path.
 */

#ifndef OA_WLAN_IPC_H
#define OA_WLAN_IPC_H

#define WLAN_IPC_SERVICE_NAME "wlan"
#define WLAN_IPC_OP_STATUS 1
#define WLAN_IPC_OP_SCAN 2
#define WLAN_IPC_OP_DISCONNECT 3
#define WLAN_IPC_OP_AP 4

#define WLAN_IPC_INVALID (-22)

#endif /* OA_WLAN_IPC_H */
