/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Small platform glue for the upstream musl dynamic linker
 * (ldso/dynlink.c) when it runs inside a statically linked EL0 executable.
 */

#include <stddef.h>
#include <sys/membarrier.h>

/* Single-threaded EL0 processes do not need the cross-thread barrier; the
 * dynamic linker calls this after installing a new TLS DTV. */
int __membarrier(int cmd, int flags) {
    (void)cmd;
    (void)flags;
    return 0;
}

/* Internal musl globals expected by upstream ldso/dynlink.c.  The normal
 * __libc_start_main/__dls2 startup path is bypassed in this static EL0
 * port, so provide the few read-only globals it references. */
__attribute__((visibility("hidden"))) size_t __hwcap;
__attribute__((visibility("hidden"))) const char __libc_version[] = "1.2.5";
