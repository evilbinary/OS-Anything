/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Entry point of the upstream Rust NSH runtime (/bin/nsh) on OS-Anything.
 */

#include "mk.h"

extern int osa_tls_init(void);
extern void osa_run_init_array(void);
extern int nsh_ewokos_main(int argc, const char *const *argv);

static void wait_for_vfs(void) {
    for (int i = 0; i < 1000; i++) {
        int ep = 0;
        int version = 0;
        if (mk_service_lookup("vfs", 1, &ep, &version) == 0 && ep > 0) {
            return;
        }
        mk_sleep(10);
    }
}

int main(void) {
    wait_for_vfs();
    if (osa_tls_init() != 0) {
        static const char msg[] = "[nsh] TLS init failed\n";
        extern long oa_write(int fd, const void *buf, unsigned long len);
        oa_write(1, msg, sizeof(msg) - 1);
        return 1;
    }
    osa_run_init_array();
    static const char *argv[] = {
        "nsh",
        "--daemon",
        "--app-id",
        "desktop",
        "/apps/desktop",
        0,
    };
    return nsh_ewokos_main(5, argv);
}
