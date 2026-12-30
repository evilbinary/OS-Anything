/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Public IPC message layout and protocol constants used by runtime clients
 * and service implementations.  This header is transport-neutral: component
 * code calls the unified runtime API or service bindings, never mk_*.
 */

#ifndef OA_IPC_H
#define OA_IPC_H

#define OA_IPC_MSG_WORDS 10
#define OA_IPC_TIMER_HZ 1000
#define OA_IPC_MAX_ENDPOINTS 32

#define OA_IPC_EPIPE (-32)
#define OA_IPC_EAGAIN (-11)
#define OA_IPC_EBUSY (-16)
#define OA_IPC_EINVAL (-22)

typedef struct {
    unsigned long label;
    unsigned long words[OA_IPC_MSG_WORDS];
    long from;
    long code;
    unsigned int rights;
    unsigned int reserved;
    unsigned int cap;
    unsigned int uid;   /* kernel-filled sender uid */
} oa_ipc_msg_t;

/* Endpoint slots are fixed by the microkernel profile. */
#define OA_EP_CONSOLE 1
#define OA_EP_CLOCK 2
#define OA_EP_SHELL 3
#define OA_EP_VFS 4
#define OA_EP_SERVICE 5
#define OA_EP_TEST 6
#define OA_EP_BLOCK 7
#define OA_EP_DISPLAY 8
#define OA_EP_NET 9
#define OA_EP_GPIO 10
#define OA_EP_FAN 11
#define OA_EP_XSERVER 12
#define OA_EP_INPUT 13
#define OA_EP_WLAN 14
#define OA_EP_IDENTITY 15
#define OA_EP_POLICY 16
#define OA_EP_AUDIT 17
#define OA_EP_LOGIN 18
#define OA_EP_GPU 19
#define OA_EP_LOG 20
#define OA_EP_AUDIO 21
#define OA_EP_BT 22
#define OA_EP_CAMERA 23
#define OA_EP_POWER 24

#define OA_CAP_OBJ_ENDPOINT 1
#define OA_CAP_OBJ_IRQ 2
#define OA_CAP_OBJ_SHM 3
#define OA_CAP_OBJ_DEVICE 4
#define OA_CAP_OBJ_NOTIFY 5

#define OA_IRQ_ROLE_UART 1
#define OA_IRQ_ROLE_TIMER 2
#define OA_IRQ_ROLE_BLOCK 3
#define OA_IRQ_ROLE_MAX 8

#define OA_NOTIFY_RIGHT_SIGNAL (1U << 0)
#define OA_NOTIFY_RIGHT_WAIT (1U << 1)
#define OA_NOTIFY_SIGNAL_WAKE_ALL 0
#define OA_NOTIFY_SIGNAL_WAKE_ONE 1

#define OA_SHM_READ (1U << 0)
#define OA_SHM_WRITE (1U << 1)
#define OA_SHM_CREATE_CONTIG (1U << 0)
#define OA_SHM_CREATE_NOCACHE (1U << 1)

#define OA_EVENT_IPC (1UL << 0)
#define OA_EVENT_UART (1UL << 1)
#define OA_EVENT_IRQ (1UL << 2)

#define OA_IPC_OP_CONSOLE_WRITE 1
#define OA_IPC_OP_CONSOLE_READ 2
#define OA_IPC_OP_CONSOLE_WRITE_ASYNC 3
#define OA_IPC_OP_LOG_WRITE 1
#define OA_IPC_OP_CLOCK_GET 1
#define OA_IPC_OP_CLOCK_SLEEP 2
#define OA_IPC_OP_SHELL_START 1
#define OA_IPC_OP_REPLY 0

/* Encode a bounded text payload into words[0] length + words[1..] bytes. */
static inline void oa_ipc_msg_set(oa_ipc_msg_t *msg, const char *text,
                                  unsigned long len) {
    if (!msg) {
        return;
    }
    unsigned long max = (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long);
    if (len > max) {
        len = max;
    }
    msg->words[0] = len;
    unsigned char *dst = (unsigned char *)&msg->words[1];
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = text ? (unsigned char)text[i] : 0;
    }
}

#endif /* OA_IPC_H */
