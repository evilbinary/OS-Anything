/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_MICROKERNEL_H
#define OA_MICROKERNEL_H

/* Bootstrap endpoints and service labels.  The IPC mechanism itself lives in
 * the replaceable ipc component (ipc.v1). */
#define MK_EP_CONSOLE 1
#define MK_EP_CLOCK 2
#define MK_EP_SHELL 3

#define MK_SYS_IPC_RECV 2
#define MK_SYS_IPC_REPLY 3
#define MK_SYS_IPC_CALL 4
#define MK_SYS_CLOCK_GET 5
#define MK_SYS_IPC_TRY_RECV 6
#define MK_SYS_YIELD 7
#define MK_SYS_EXIT 8
#define MK_SYS_TASK_INFO 9
#define MK_SYS_SPAWN 10
#define MK_SYS_WAIT 11

#define MK_EVENT_IPC (1UL << 0)
#define MK_EVENT_UART (1UL << 1)

#define MK_OP_CONSOLE_WRITE 1
#define MK_OP_CLOCK_GET 1
#define MK_OP_CLOCK_SLEEP 2
#define MK_OP_SHELL_START 1
#define MK_OP_REPLY 0

#endif
