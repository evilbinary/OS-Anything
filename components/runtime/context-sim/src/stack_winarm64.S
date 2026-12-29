/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Windows ARM64 helper: switch SP to a low simulated user stack and call
 * fn(arg).  fn never returns (the simulated process exits by ending the
 * host thread).  Keeps host pointers below 2 GiB for LLP64 legacy syscall
 * argument casts.
 */

#if defined(_WIN32) && defined(__aarch64__)

    .text
    .globl sim_win_call_on_stack
    .p2align 2
sim_win_call_on_stack:
    bic x3, x0, #15
    mov sp, x3
    mov x0, x2
    blr x1
    brk #0

#endif
