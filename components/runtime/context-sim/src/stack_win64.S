/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Windows x64 helper: switch RSP to a low simulated user stack and call
 * fn(arg).  fn never returns (the simulated process exits by ending the
 * host thread).  Keeps host pointers below 2 GiB for LLP64 legacy syscall
 * argument casts.
 */

#if defined(_WIN32) && defined(__x86_64__)

    .text
    .globl sim_win64_call_on_stack
    .def sim_win64_call_on_stack; .scl 2; .type 32; .endef
sim_win64_call_on_stack:
    /* rcx = stack_top, rdx = fn, r8 = arg */
    and $-16, %rsp
    mov %rcx, %rsp
    and $-16, %rsp
    sub $32, %rsp
    mov %r8, %rcx
    call *%rdx
    ud2

#endif
