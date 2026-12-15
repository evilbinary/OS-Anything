/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 */

#include "mk.h"

#define SHM_ID 1
#define NOTIFY_ID 1
#define SHM_VA 0x48710000UL
#define SHM_MAGIC 0x53484D31UL
#define SHM_PEER 0x50454552UL
#define SHM_PAGE2 0x50414732UL

static const char g_notify[] = "[shm-peer] async notify\n";
static const char g_notify2[] = "[shm-peer] async queued\n";

static long send_console(const char *text, unsigned long len) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_CONSOLE_WRITE;
    msg.words[0] = len;
    memcpy(&msg.words[1], text, len);
    long rc = -11;
    for (int i = 0; i < 200000 && rc == -11; i++) {
        rc = mk_ipc_send(MK_EP_CONSOLE, &msg);
        if (rc == -11) {
            mk_yield();
        }
    }
    return rc;
}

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
        mk_exit(1);
        return 1;
    }

    page[1] = SHM_PEER;
    page[2] = (unsigned long)mk_getcpu();
    page[512] = SHM_PAGE2;
    __asm__ volatile("dmb ish" ::: "memory");

    long nrc = -1;
    for (int i = 0; i < 200000; i++) {
        nrc = mk_notify_signal(NOTIFY_ID, 1UL);
        if (nrc == 0) {
            break;
        }
        mk_yield();
    }
    if (nrc < 0) {
        mk_console_puts("[shm-peer] notify failed\n");
    }

    long send_rc = send_console(g_notify, sizeof(g_notify) - 1);
    if (send_rc < 0) {
        mk_console_puts("[shm-peer] async failed\n");
    }
    send_rc = send_console(g_notify2, sizeof(g_notify2) - 1);
    if (send_rc < 0) {
        mk_console_puts("[shm-peer] async2 failed\n");
    }

    mk_exit(0);
    return 0;
}
