/*
 * OS-Anything
 * SPDX-License-Identifier: Apache-2.0
 *
 * Minimal wasm32 setjmp/longjmp stubs.  The musl web workloads do not use
 * non-local jumps; keeping the symbols present lets the shared libc object
 * set link cleanly.
 */

typedef unsigned long __jmp_buf_wasm[6];

int setjmp(__jmp_buf_wasm env[1]) {
    (void)env;
    return 0;
}

int _setjmp(__jmp_buf_wasm env[1]) {
    (void)env;
    return 0;
}

void longjmp(__jmp_buf_wasm env[1], int val) {
    (void)env;
    (void)val;
    __builtin_trap();
}

void _longjmp(__jmp_buf_wasm env[1], int val) {
    (void)env;
    (void)val;
    __builtin_trap();
}
