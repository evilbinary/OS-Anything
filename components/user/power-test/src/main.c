/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Huawei Gaokun3 EC battery smoke test: samples the EC twice, checks the
 * 0..100% / 2.5..20 V range and records the result in /fat/POWER_TEST.TXT.
 */

#include "fs.h"
#include "libuser.h"
#include "mk.h"
#include "power.h"

#include <string.h>

static void test_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write_async(text, strlen(text));
    }
}

int main(void) {
    char line[256];
    power_status_t st;
    memset(&st, 0, sizeof(st));
    int ok = 1;
    if (power_init() != 0) {
        ok = 0;
    }
    int rc1 = -1, rc2 = -1;
    if (ok) {
        rc1 = power_poll();
        rc2 = power_poll();
        if (rc1 != 0 || rc2 != 0) {
            ok = 0;
        }
    }
    (void)power_get_status(&st);
    if (ok && (!st.ready ||
              (st.battery_present && (st.capacity_percent > 100u ||
                                      st.voltage_mv < 2500u ||
                                      st.voltage_mv > 20000u)))) {
        ok = 0;
    }
    oa_snprintf(line, sizeof(line),
                "[power-test] %s ready=%u present=%u ac=%u charging=%u "
                "state=%u/%s cap=%u%% %umV %dmA rc=%d/%d polls=%u err=%s\n",
                ok ? "ok" : "failed", st.ready, st.battery_present,
                st.ac_online, st.charging, st.charge_state, st.state_name,
                st.capacity_percent, st.voltage_mv, st.current_ma, rc1, rc2,
                st.polls, st.last_error);
    test_log(line);
    long fd = fs_open("/fat/POWER_TEST.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, line, strlen(line));
        (void)fs_close(fd);
    }
    return ok ? 0 : 1;
}
