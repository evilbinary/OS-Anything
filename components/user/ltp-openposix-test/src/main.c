/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

extern void ltp_openposix_run_all(void);

int main(void) {
    ltp_openposix_run_all();
    return 0;
}
