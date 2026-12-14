/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 */

#include "fs_ipc.h"
#include "mk.h"
#include "service.h"

static long rofs_mkdir(const service_cap_handle_t *cap, const char *name) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_MKDIR;
    char *path = (char *)&msg.words[0];
    int i = 0;
    while (name[i] && i + 1 < (int)sizeof(msg.words)) {
        path[i] = name[i];
        i++;
    }
    path[i] = 0;
    long call = mk_ipc_call_cap(cap->endpoint, cap->cap, &msg);
    if (call < 0) {
        return call;
    }
    return msg.code;
}

int main(void) {
    service_cap_handle_t read_cap;
    int rc = oa_service_cap_request("vfs", 1, FS_RIGHT_READ, &read_cap);
    if (rc < 0 || read_cap.endpoint <= 0 || read_cap.cap == 0) {
        mk_console_puts("[rofs] read cap failed\n");
        mk_exit(1);
        return 1;
    }

    long denied = rofs_mkdir(&read_cap, "/rofs-denied");
    mk_console_puts(denied < 0 ? "[rofs] mkdir denied\n"
                               : "[rofs] mkdir allowed\n");

    service_cap_handle_t too_broad;
    rc = service_cap_derive(&read_cap, FS_RIGHT_WRITE, &too_broad);
    mk_console_puts(rc < 0 ? "[rofs] derive denied\n"
                           : "[rofs] derive allowed\n");

    service_cap_handle_t full_cap;
    rc = oa_service_cap_request("vfs", 1, 0, &full_cap);
    if (rc < 0 || full_cap.endpoint <= 0 || full_cap.cap == 0) {
        mk_console_puts("[rofs] full cap failed\n");
        mk_exit(1);
        return 1;
    }

    service_cap_handle_t child;
    rc = service_cap_derive(&full_cap, FS_RIGHT_READ, &child);
    if (rc < 0 || child.cap == 0) {
        mk_console_puts("[rofs] derive child failed\n");
        mk_exit(1);
        return 1;
    }

    long child_mkdir = rofs_mkdir(&child, "/rofs-child");
    mk_console_puts(child_mkdir < 0 ? "[rofs] child mkdir denied\n"
                                    : "[rofs] child mkdir allowed\n");

    long parent_mkdir = rofs_mkdir(&full_cap, "/rofs-parent");
    mk_console_puts(parent_mkdir == 0 ? "[rofs] parent mkdir allowed\n"
                                      : "[rofs] parent mkdir denied\n");

    long revoke = mk_cap_revoke_token(child.cap);
    mk_console_puts(revoke == 0 ? "[rofs] child revoked\n"
                                : "[rofs] child revoke failed\n");

    long revoked_mkdir = rofs_mkdir(&child, "/rofs-revoked");
    mk_console_puts(revoked_mkdir < 0 ? "[rofs] revoked call denied\n"
                                      : "[rofs] revoked call allowed\n");

    long parent_again = rofs_mkdir(&full_cap, "/rofs-parent2");
    mk_console_puts(parent_again == 0 ? "[rofs] parent still allowed\n"
                                      : "[rofs] parent revoked\n");

    mk_exit(0);
    return 0;
}
