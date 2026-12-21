/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent child-process waiting helper on top of oa_wait_raw().
 */

#include "libuser.h"

long oa_waitpid(long pid, int *status, int nohang) {
    int raw = 0;
    for (;;) {
        long rc = oa_wait_raw(pid, &raw, nohang);
        if (rc == -11 && !nohang) {
            long sleep_rc = oa_sleep_ms(2);
            if (sleep_rc < 0 && sleep_rc != -95 && sleep_rc != -38) {
                return sleep_rc;
            }
            continue;
        }
        if (rc < 0) {
            return rc;
        }
        if (status) {
            if (raw < 0) {
                *status = (-raw) & 0x7f;
            } else {
                *status = (raw & 0xff) << 8;
            }
        }
        return rc;
    }
}
