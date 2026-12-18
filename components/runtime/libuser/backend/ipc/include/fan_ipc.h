/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * fan.v1 IPC wire constants.  Callers use the function-call API in fan.h;
 * fan.c dispatches either to a direct driver ops table or to these IPC ops.
 */

#ifndef OA_FAN_IPC_H
#define OA_FAN_IPC_H

#define FAN_IPC_NAME_MAX 16UL

#define FAN_IPC_OP_OPEN 1
#define FAN_IPC_OP_CLOSE 2
#define FAN_IPC_OP_SET_LEVEL 3
#define FAN_IPC_OP_GET_LEVEL 4
#define FAN_IPC_OP_GET_TEMP 5

#define FAN_IPC_INVALID (-22)
#define FAN_IPC_NO_DEVICE (-6)
#define FAN_IPC_NO_MEMORY (-12)

#endif /* OA_FAN_IPC_H */
