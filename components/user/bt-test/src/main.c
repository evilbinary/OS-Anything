/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * WCN6855 Bluetooth HCI smoke test: downloads UART firmware, performs HCI
 * Reset, queries HCI Read BD_ADDR and writes /fat/BT_TEST.TXT.
 */

#include "bluetooth.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

#include <string.h>

static void test_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write_async(text, strlen(text));
    }
}

int main(void) {
    char line[320];
    bt_status_t st;
    uint8_t event[BT_EVENT_MAX];
    memset(&st, 0, sizeof(st));
    memset(event, 0, sizeof(event));
    int ok = 1;
    test_log("[bt-test] starting\n");
    if (bt_init() != 0) {
        ok = 0;
    }
    int hci_rc = -1;
    if (ok) {
        hci_rc = bt_command(0x1009, 0, 0, event, sizeof(event));
        if (!(hci_rc >= 12 && event[0] == 0x0e && event[5] == 0 &&
              event[3] == 0x09 && event[4] == 0x10)) {
            ok = 0;
        }
    }
    (void)bt_get_status(&st);
    if (!st.ready) {
        ok = 0;
    }
    /* BD_ADDR returned in little-endian byte order. */
    oa_snprintf(line, sizeof(line),
                "[bt-test] %s ready=%u board=%04x product=%x soc=%x rom=%x "
                "patch=%x addr=%02x:%02x:%02x:%02x:%02x:%02x "
                "hci=%02x:%02x:%02x:%02x:%02x:%02x hci_rc=%d cmds=%u "
                "events=%u fw=%s nvm=%s err=%s",
                ok ? "ok" : "failed", st.ready, st.board, st.product, st.soc,
                st.rom, st.patch, st.address[5], st.address[4], st.address[3],
                st.address[2], st.address[1], st.address[0], event[11],
                event[10], event[9], event[8], event[7], event[6], hci_rc,
                st.commands, st.events, st.firmware, st.nvm, st.last_error);
    test_log(line);
    test_log("\n");
    long fd = fs_open("/fat/BT_TEST.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, line, strlen(line));
        (void)fs_write(fd, "\n", 1);
        (void)fs_close(fd);
    }
    return ok ? 0 : 1;
}
