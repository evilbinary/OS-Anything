/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_MICROKERNEL_H
#define OA_MICROKERNEL_H

#define MK_MSG_WORDS 6
#define MK_EP_MAX 8

#define MK_EP_CONSOLE 1
#define MK_EP_CLOCK 2

#define MK_CAP_DEBUG (1UL << 0)
#define MK_CAP_CLOCK (1UL << 1)
#define MK_CAP_EP(ep) (1UL << (4 + (ep)))

#define MK_SYS_DEBUG_WRITE 1
#define MK_SYS_IPC_RECV 2
#define MK_SYS_IPC_REPLY 3
#define MK_SYS_IPC_CALL 4
#define MK_SYS_CLOCK_GET 5
#define MK_SYS_YIELD 7
#define MK_SYS_EXIT 8

#define MK_OP_CONSOLE_WRITE 1
#define MK_OP_CLOCK_GET 1
#define MK_OP_CLOCK_SLEEP 2
#define MK_OP_REPLY 0

#define MK_EPIPE (-32)
#define MK_EAGAIN (-11)
#define MK_EBUSY (-16)
#define MK_EINVAL (-22)

typedef struct {
    unsigned long label;
    unsigned long words[MK_MSG_WORDS];
    long from;
    long code;
} mk_msg_t;

#endif
