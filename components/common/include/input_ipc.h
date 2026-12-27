/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Input IPC wire protocol shared by usb (server) and input-usb-ipc
 * (client).  The input service is exposed alongside block.v1 on the usb
 * service endpoint; opcodes start at 0x100 so they cannot collide with
 * generated block.v1 operations.
 */

#ifndef OA_INPUT_IPC_H
#define OA_INPUT_IPC_H

#define OA_INPUT_IPC_SERVICE_NAME "usb"
#define OA_INPUT_IPC_DEFAULT_ENDPOINT 8

#define OA_INPUT_IPC_OP_POLL 0x100UL
#define OA_INPUT_IPC_OP_READ 0x101UL
#define OA_INPUT_IPC_OP_PUSH 0x102UL

#define OA_INPUT_IPC_WORD_KB_READY 0
#define OA_INPUT_IPC_WORD_MOUSE_READY 1
#define OA_INPUT_IPC_WORD_PENDING 2
#define OA_INPUT_IPC_WORD_TOUCH_READY 3

#define OA_INPUT_IPC_WORD_TYPE 0
#define OA_INPUT_IPC_WORD_CODE 1
#define OA_INPUT_IPC_WORD_VALUE 2
#define OA_INPUT_IPC_WORD_X 3
#define OA_INPUT_IPC_WORD_Y 4
#define OA_INPUT_IPC_WORD_WHEEL 5

#endif /* OA_INPUT_IPC_H */
