/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Root session launcher for headless desktop profiles.  It waits for the
 * auth/vfs/xserver services, prepares the desktop user's writable output
 * directory plus a root-only canary, then authenticates the default admin
 * through OA_EP_LOGIN.  The login manager performs the privileged
 * rt_spawn_user("yui-shell", uid=1000), so the desktop and every yui-app
 * child run under the target uid instead of root.
 */

#include "runtime.h"
#include "service_client.h"
#include "fs.h"
#include "oa_auth_types.h"
#include "oa_auth_wire.h"
#include "libuser.h"

#include <string.h>

static int wait_service(const char *name) {
    for (int i = 0; i < 2000; i++) {
        int ep = 0;
        int version = 0;
        if (oa_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        rt_sleep_ticks(1);
    }
    return -1;
}

static int copy_text(char *out, unsigned long cap, const char *src,
                     unsigned long len) {
    if (!out || cap == 0 || !src || len + 1 > cap) {
        return 0;
    }
    for (unsigned long i = 0; i < len; i++) {
        char c = src[i];
        if (c == '\r' || c == '\n') {
            break;
        }
        out[i] = c;
    }
    out[len] = 0;
    return 1;
}

static int parse_u32(const char *text, unsigned long len, unsigned long *out) {
    if (!out || len == 0 || len > 10) {
        return 0;
    }
    unsigned long value = 0;
    for (unsigned long i = 0; i < len; i++) {
        if (text[i] < '0' || text[i] > '9') {
            return 0;
        }
        value = value * 10 + (unsigned long)(text[i] - '0');
    }
    *out = value;
    return 1;
}

static int read_login_conf(char *user, unsigned long user_cap,
                           char *pin, unsigned long pin_cap,
                           int *uid, char *app, unsigned long app_cap) {
    long fd = fs_open("/etc/login.conf", FS_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    char buf[256];
    long n = fs_read((int)fd, buf, sizeof(buf) - 1);
    (void)fs_close((int)fd);
    if (n <= 0) {
        return 0;
    }
    buf[n] = 0;
    int have_user = 0;
    int have_pin = 0;
    int have_uid = 0;
    int have_app = 0;
    long pos = 0;
    while (pos < n) {
        long start = pos;
        while (pos < n && buf[pos] != '\n') {
            pos++;
        }
        long end = pos;
        if (pos < n) {
            pos++;
        }
        if (end > start && buf[end - 1] == '\r') {
            end--;
        }
        long eq = start;
        while (eq < end && buf[eq] != '=') {
            eq++;
        }
        if (eq <= start || eq >= end) {
            continue;
        }
        const char *key = &buf[start];
        unsigned long key_len = (unsigned long)(eq - start);
        const char *val = &buf[eq + 1];
        unsigned long val_len = (unsigned long)(end - eq - 1);
        if (key_len == 4 && key[0] == 'u' && key[1] == 's' &&
            key[2] == 'e' && key[3] == 'r') {
            have_user = copy_text(user, user_cap, val, val_len);
        } else if (key_len == 3 && key[0] == 'p' && key[1] == 'i' &&
                   key[2] == 'n') {
            have_pin = copy_text(pin, pin_cap, val, val_len);
        } else if (key_len == 3 && key[0] == 'u' && key[1] == 'i' &&
                   key[2] == 'd') {
            unsigned long parsed = 0;
            if (parse_u32(val, val_len, &parsed) && parsed > 0 &&
                parsed < 0x7fffffffUL) {
                *uid = (int)parsed;
                have_uid = 1;
            }
        } else if (key_len == 3 && key[0] == 'a' && key[1] == 'p' &&
                   key[2] == 'p') {
            have_app = copy_text(app, app_cap, val, val_len);
        }
    }
    return have_user && have_pin && have_uid && have_app &&
           user[0] && pin[0] && app[0] && *uid > 0;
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
    if (rt_getuid() != 0) {
        rt_exit(1);
    }
    if (wait_service("vfs") < 0 || wait_service("identity") < 0 ||
        wait_service("policy") < 0 || wait_service("audit") < 0 ||
        wait_service("login") < 0 || wait_service("xserver") < 0 ||
        wait_service("console") < 0) {
        rt_console_puts("[session] services ok=0\n");
        rt_exit(1);
    }
    char login_user[32];
    char login_pin[64];
    char login_app[32];
    int login_uid = 0;
    if (!read_login_conf(login_user, sizeof(login_user),
                         login_pin, sizeof(login_pin), &login_uid,
                         login_app, sizeof(login_app))) {
        rt_console_puts("[session] login config ok=0\n");
        rt_exit(1);
    }
    int prepared = prepare_dir(login_uid) && prepare_canary();
    rt_console_puts(prepared ? "[session] prepare ok=1\n"
                             : "[session] prepare ok=0\n");
    if (!prepared) {
        rt_exit(1);
    }

    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_LGW_OP_LOGIN;
    oa_wire_put_text(msg.words, 0, 4, login_user);
    oa_wire_put_text(msg.words, 4, 4, login_pin);
    oa_wire_put_text(msg.words, 8, 2, login_app);
    long rc = rt_ipc_call(OA_EP_LOGIN, &msg);
    if (rc < 0 || msg.code != 0) {
        rt_console_puts("[session] login ok=0\n");
        rt_exit(1);
    }
    int login_ok = msg.words[1] == (unsigned long)login_uid;
    if (!login_ok) {
        rt_console_puts("[session] login ok=0\n");
        rt_exit(1);
    }
    {
        char line[48];
        int n = oa_snprintf(line, sizeof(line),
                            "[session] login ok=1 uid=%d\n", login_uid);
        if (n > 0) {
            rt_console_puts(line);
        }
    }

    oa_ipc_msg_t st;
    memset(&st, 0, sizeof(st));
    st.label = OA_LGW_OP_STATUS;
    rc = rt_ipc_call(OA_EP_LOGIN, &st);
    int active = rc >= 0 && st.code == 0 &&
                 st.words[0] == OA_LGW_STATE_ACTIVE &&
                 st.words[1] == (unsigned long)login_uid;
    rt_console_puts(active ? "[session] active ok=1\n"
                           : "[session] active ok=0\n");
    if (!active) {
        rt_exit(1);
    }

    /* Stay alive as the root login layer and observe session switch/logout. */
    uint32_t last_uid = (uint32_t)st.words[1];
    for (;;) {
        rt_sleep_ticks(10);
        oa_ipc_msg_t cur;
        memset(&cur, 0, sizeof(cur));
        cur.label = OA_LGW_OP_STATUS;
        long qrc = rt_ipc_call(OA_EP_LOGIN, &cur);
        if (qrc < 0 || cur.code != 0) {
            continue;
        }
        uint32_t state = (uint32_t)cur.words[0];
        if (state == OA_LGW_STATE_IDLE) {
            rt_console_puts("[session] logout ok=1\n");
            rt_exit(0);
        }
        uint32_t uid = (uint32_t)cur.words[1];
        if (state == OA_LGW_STATE_ACTIVE && uid != 0 && uid != last_uid) {
            char line[64];
            int n = oa_snprintf(line, sizeof(line),
                                "[session] switch ok=1 uid=%u\n",
                                (unsigned int)uid);
            if (n > 0) {
                rt_console_puts(line);
            }
            last_uid = uid;
        }
    }
}
