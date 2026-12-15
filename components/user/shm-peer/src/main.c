/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "mk.h"

#define SHM_ID 1
#define SHM_VA 0x48710000UL
#define SHM_MAGIC 0x53484D31UL
#define SHM_PEER 0x50454552UL

static const char g_notify[] = "[shm-peer] async notify\n";

int main(void) {
    long rc = -1;
    for (int i = 0; i < 200000; i++) {
        rc = mk_shm_map(SHM_ID, SHM_VA, MK_SHM_READ | MK_SHM_WRITE);
        if (rc == 0) {
            break;
        }
        mk_yield();
    }
    if (rc < 0) {
        mk_console_puts("[shm-peer] map failed\n");
        mk_exit(1);
        return 1;
    }

    volatile unsigned long *page = (volatile unsigned long *)SHM_VA;
    if (page[0] != SHM_MAGIC) {
        mk_console_puts("[shm-peer] bad magic\n");
        (void)mk_shm_unmap(SHM_ID, SHM_VA);
        mk_exit(1);
        return 1;
    }

    page[1] = SHM_PEER;
    page[2] = (unsigned long)mk_getcpu();

    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_CONSOLE_WRITE;
    msg.words[0] = sizeof(g_notify) - 1;
    memcpy(&msg.words[1], g_notify, sizeof(g_notify) - 1);
    long send_rc = -11;
    for (int i = 0; i < 200000 && send_rc == -11; i++) {
        send_rc = mk_ipc_send(MK_EP_CONSOLE, &msg);
        if (send_rc == -11) {
            mk_yield();
        }
    }
    if (send_rc < 0) {
        mk_console_puts("[shm-peer] async failed\n");
    }

    (void)mk_shm_unmap(SHM_ID, SHM_VA);
    mk_exit(0);
    return 0;
}
