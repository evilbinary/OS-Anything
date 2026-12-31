/*
 * OS-Anything
 * SPDX-License-Identifier: Apache-2.0
 *
 * wasm32 replacement for the architecture syscall cancellation-point
 * assembly.  The web runtime is single-threaded, so cancellation checks fold
 * into the ordinary libuser musl syscall bridge.
 */

long __oa_musl_syscall(long nr, long a0, long a1, long a2, long a3,
                       long a4, long a5);

long __syscall_cp_asm(volatile void *cancel, long nr, long a0, long a1,
                      long a2, long a3, long a4, long a5) {
    (void)cancel;
    return __oa_musl_syscall(nr, a0, a1, a2, a3, a4, a5);
}

const char __cp_begin[1] = {0};
const char __cp_end[1] = {0};
const char __cp_cancel[1] = {0};
