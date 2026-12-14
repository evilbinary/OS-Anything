/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 */

#include "fs_ipc.h"
#include "mk.h"
#include "service.h"

int main(void) {
    service_cap_handle_t handle;
    int rc = oa_service_cap_request("vfs", 1, FS_RIGHT_READ, &handle);
    if (rc < 0 || handle.endpoint <= 0) {
        mk_console_puts("[rofs] cap request failed\n");
        mk_exit(1);
        return 1;
    }

    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_MKDIR;
    char *path = (char *)&msg.words[0];
    const char *name = "/rofs-denied";
    int i = 0;
    while (name[i] && i + 1 < (int)sizeof(msg.words)) {
        path[i] = name[i];
        i++;
    }
    path[i] = 0;

    long call = mk_ipc_call(handle.endpoint, &msg);
    if (call < 0 || msg.code < 0) {
        mk_console_puts("[rofs] mkdir denied\n");
    } else {
        mk_console_puts("[rofs] mkdir allowed\n");
    }
    mk_exit(0);
    return 0;
}
