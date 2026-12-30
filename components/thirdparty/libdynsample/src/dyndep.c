/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Dependency shared object for the EL0 dynamic loader test: also carries a
 * dynamic TLS variable to exercise DTPMOD/DTPREL/TLSDESC relocations.
 */

__thread int dyn_tls_counter = 5;

int dyn_dep_value(void) {
    return 100;
}

int dyn_tls_bump(void) {
    return ++dyn_tls_counter;
}

int dyn_tls_get(void) {
    return dyn_tls_counter;
}
