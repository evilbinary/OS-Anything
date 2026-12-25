/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Root session launcher for headless desktop profiles.  It waits for the
 * auth/vfs/xserver services, prepares the desktop user's writable output
 * directory plus a root-only canary, then authenticates the default admin
 * through MK_EP_LOGIN.  The login manager performs the privileged
 * mk_spawn_user("yui-shell", uid=1000), so the desktop and every yui-app
 * child run under the target uid instead of root.
 */

#include "mk.h"
#include "fs.h"
#include "service.h"
#include "oa_auth_types.h"
#include "oa_auth_wire.h"
#include "oa_config.h"
#include "libuser.h"

#include <string.h>

static int wait_service(const char *name) {
    for (int i = 0; i < 2000; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        mk_sleep_ticks(1);
    }
    return -1;
}

static int prepare_dir(int uid) {
    long rc = fs_mkdir("/ext2/uhome");
    if (rc < 0 && rc != -17) {
        return 0;
    }
    return fs_chown("/ext2/uhome", uid, uid) == 0 &&
           fs_chmod("/ext2/uhome", 0700) == 0;
}

static int prepare_canary(void) {
    long rc = fs_mkdir("/system");
    if (rc < 0 && rc != -17) {
        return 0;
    }
    long fd = fs_open("/system/rootkey",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0) {
        return 0;
    }
    long n = fs_write((int)fd, "root-secret\n", 12);
    (void)fs_close((int)fd);
    return n == 12 && fs_chown("/system/rootkey", 0, 0) == 0 &&
           fs_chmod("/system/rootkey", 0600) == 0;
}

int main(void) {
    if (mk_getuid() != 0) {
        mk_exit(1);
    }
    if (wait_service("vfs") < 0 || wait_service("identity") < 0 ||
        wait_service("policy") < 0 || wait_service("audit") < 0 ||
        wait_service("login") < 0 || wait_service("xserver") < 0 ||
        wait_service("console") < 0) {
        mk_console_puts("[session] services ok=0\n");
        mk_exit(1);
    }
    const char *login_user =
        oa_instance_config_get("session-launcher", "config.login.user");
    const char *login_pin =
        oa_instance_config_get("session-launcher", "config.login.pin");
    const char *login_app =
        oa_instance_config_get("session-launcher", "config.login.app");
    int login_uid =
        oa_instance_config_get_int("session-launcher", "config.login.uid", -1);
    if (!login_user || !login_user[0] || !login_pin || !login_pin[0] ||
        !login_app || !login_app[0] || login_uid <= 0) {
        mk_console_puts("[session] login config ok=0\n");
        mk_exit(1);
    }
    int prepared = prepare_dir(login_uid) && prepare_canary();
    mk_console_puts(prepared ? "[session] prepare ok=1\n"
                             : "[session] prepare ok=0\n");
    if (!prepared) {
        mk_exit(1);
    }

    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_LGW_OP_LOGIN;
    oa_wire_put_text(msg.words, 0, 4, login_user);
    oa_wire_put_text(msg.words, 4, 4, login_pin);
    oa_wire_put_text(msg.words, 8, 2, login_app);
    long rc = mk_ipc_call(MK_EP_LOGIN, &msg);
    if (rc < 0 || msg.code != 0) {
        mk_console_puts("[session] login ok=0\n");
        mk_exit(1);
    }
    int login_ok = msg.words[1] == (unsigned long)login_uid;
    if (!login_ok) {
        mk_console_puts("[session] login ok=0\n");
        mk_exit(1);
    }
    {
        char line[48];
        int n = oa_snprintf(line, sizeof(line),
                            "[session] login ok=1 uid=%d\n", login_uid);
        if (n > 0) {
            mk_console_puts(line);
        }
    }

    mk_msg_t st;
    memset(&st, 0, sizeof(st));
    st.label = OA_LGW_OP_STATUS;
    rc = mk_ipc_call(MK_EP_LOGIN, &st);
    int active = rc >= 0 && st.code == 0 &&
                 st.words[0] == OA_LGW_STATE_ACTIVE &&
                 st.words[1] == (unsigned long)login_uid;
    mk_console_puts(active ? "[session] active ok=1\n"
                           : "[session] active ok=0\n");
    if (!active) {
        mk_exit(1);
    }

    /* Stay alive as the root login layer and observe session switch/logout. */
    uint32_t last_uid = (uint32_t)st.words[1];
    for (;;) {
        mk_sleep_ticks(10);
        mk_msg_t cur;
        memset(&cur, 0, sizeof(cur));
        cur.label = OA_LGW_OP_STATUS;
        long qrc = mk_ipc_call(MK_EP_LOGIN, &cur);
        if (qrc < 0 || cur.code != 0) {
            continue;
        }
        uint32_t state = (uint32_t)cur.words[0];
        if (state == OA_LGW_STATE_IDLE) {
            mk_console_puts("[session] logout ok=1\n");
            mk_exit(0);
        }
        uint32_t uid = (uint32_t)cur.words[1];
        if (state == OA_LGW_STATE_ACTIVE && uid != 0 && uid != last_uid) {
            char line[64];
            int n = oa_snprintf(line, sizeof(line),
                                "[session] switch ok=1 uid=%u\n",
                                (unsigned int)uid);
            if (n > 0) {
                mk_console_puts(line);
            }
            last_uid = uid;
        }
    }
}
