/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Non-root user probe spawned by identity-selftest with uid=1001 and only
 * the console endpoint cap.  It verifies that the uid was applied before
 * wake, that the minimal cap set works, and that root-only operations fail.
 */

#include "mk.h"
#include "service.h"
#include "oa_auth_types.h"

static int text_contains(const char *text, const char *needle) {
    if (!text || !needle || !needle[0]) {
        return 0;
    }
    for (const char *p = text; *p; p++) {
        const char *a = p;
        const char *b = needle;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (!*b) {
            return 1;
        }
    }
    return 0;
}

int main(void) {
    long uid = mk_getuid();
    long euid = mk_geteuid();
    int uid_ok = uid == 1001 && euid == 1001;
    int cap_ok = mk_cap_token(MK_CAP_OBJ_ENDPOINT, MK_EP_CONSOLE) > 0;
    int setuid_deny = mk_setuid(0) < 0;
    int kill_deny = mk_kill(1) < 0;
    int spawn_deny = mk_spawn_user("userprobe", 0) < 0;
    char psbuf[2048];
    long pslen = mk_task_info(psbuf, sizeof(psbuf));
    int ps_ok = pslen > 0 && text_contains(psbuf, "UID") &&
                text_contains(psbuf, "userprobe") &&
                text_contains(psbuf, "1001");
    service_cap_handle_t handle;
    memset(&handle, 0, sizeof(handle));
    int basic_ok = oa_service_cap_request("identity", 1,
                                          OA_AUTH_RIGHT_BASIC,
                                          &handle) == 0 &&
                   handle.cap != 0;
    int admin_deny = oa_service_cap_request("identity", 1,
                                            OA_AUTH_RIGHT_ADMIN,
                                            &handle) < 0;
    int policy_deny = oa_service_cap_request("policy", 1,
                                             OA_AUTH_RIGHT_BASIC,
                                             &handle) < 0;
    memset(&handle, 0, sizeof(handle));
    int audit_ok = oa_service_cap_request("audit", 1,
                                          OA_AUTH_RIGHT_BASIC,
                                          &handle) == 0 &&
                   handle.cap != 0;
    int audit_read_deny = oa_service_cap_request("audit", 1,
                                                 OA_AUTH_RIGHT_ADMIN,
                                                 &handle) < 0;
    int login_ok = oa_service_cap_request("login", 1,
                                          OA_AUTH_RIGHT_BASIC,
                                          &handle) == 0 &&
                   handle.cap != 0;
    int auth_ok = basic_ok && admin_deny && policy_deny && audit_ok &&
                  audit_read_deny && login_ok;
    int ok = uid_ok && cap_ok && setuid_deny && kill_deny && spawn_deny &&
             ps_ok && auth_ok;

    mk_console_puts("[identity-userprobe] ");
    mk_console_puts(uid_ok ? "uid=1001 " : "uid=fail ");
    mk_console_puts(cap_ok ? "cap=1 " : "cap=0 ");
    mk_console_puts(setuid_deny ? "setuid_deny=1 " : "setuid_deny=0 ");
    mk_console_puts(kill_deny ? "kill_deny=1 " : "kill_deny=0 ");
    mk_console_puts(spawn_deny ? "spawn_deny=1 " : "spawn_deny=0 ");
    mk_console_puts(ps_ok ? "ps_uid=1 " : "ps_uid=0 ");
    mk_console_puts(auth_ok ? "auth=1 " : "auth=0 ");
    mk_console_puts(ok ? "ok=1\n" : "ok=0\n");
    mk_exit(ok ? 0 : 1);
}
