/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent child-process waiting helper on top of oa_wait_raw().
 */

#include "libuser.h"

long oa_waitpid(long pid, int *status, int options) {
    int raw = 0;
    int nohang = (options & 1) != 0;
    for (;;) {
        long rc = oa_wait_raw(pid, &raw, options);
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
            if (raw >= 0 && (raw & 0x40000000) != 0) {
                *status = ((raw & 0xff) << 8) | 0x7f;
            } else if (raw >= 0 && (raw & 0x20000000) != 0) {
                *status = 0xffff;
            } else if (raw < 0) {
                *status = (-raw) & 0x7f;
            } else {
                *status = (raw & 0xff) << 8;
            }
        }
        return rc;
    }
}
