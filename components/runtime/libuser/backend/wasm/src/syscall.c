/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * libuser wasm backend: a normal syscall client.  User apps and the reused
 * kernel-posix are linked into one wasm module, so oa_wasm_syscall_trap() is
 * the standard SVC entry implemented by exception-wasm.  No host imports are
 * declared here; the remaining POSIX wrappers are shared with
 * backend/syscall/src/syscall.c.
 */

#include "libuser.h"
#include "libuser_fd.h"

extern long oa_wasm_syscall_trap(unsigned int nr, long a0, long a1, long a2,
                                 long a3, long a4, long a5);

long oa_syscall(long nr, long arg) {
    long rc = oa_wasm_syscall_trap((unsigned int)nr, arg, 0, 0, 0, 0, 0);
    (void)oa_sig_remote_check();
    return rc;
}

long oa_syscall3(long nr, long a0, long a1, long a2) {
    long rc = oa_wasm_syscall_trap((unsigned int)nr, a0, a1, a2, 0, 0, 0);
    (void)oa_sig_remote_check();
    return rc;
}

long oa_syscall6(long nr, long a0, long a1, long a2, long a3, long a4,
                 long a5) {
    long rc = oa_wasm_syscall_trap((unsigned int)nr, a0, a1, a2, a3, a4, a5);
    (void)oa_sig_remote_check();
    return rc;
}

long oa_yield(void) {
    return oa_syscall3(OA_SYS_YIELD, 0, 0, 0);
}

/* Console read has no pending byte: suspend the whole wasm system so the
 * host can resume it once the terminal supplies the next line. */
extern void oa_wasm_unwind(int reason) __attribute__((noreturn));

void oa_backend_console_wait(void) {
    oa_wasm_unwind(3);
}

/* Resident wasm app hook: park the current process in the process table and
 * unwind its stack back to the waiting parent / host boundary. */
extern int posix_proc_park_current(void);

void oa_wasm_park(void) {
    (void)posix_proc_park_current();
    oa_wasm_unwind(0);
}

/* Signal delivery uses the raw entry to avoid re-entering signal checks. */
static long oa_syscall3_raw(long nr, long a0, long a1, long a2) {
    return oa_wasm_syscall_trap((unsigned int)nr, a0, a1, a2, 0, 0, 0);
}

#define OA_SYSCALL_BACKEND_EXTERNAL 1
#include "../../syscall/src/syscall.c"
