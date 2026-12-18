/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * x86_64 collaborative context switch.  System V callee-saved registers
 * rbx, rbp, r12-r15 are saved below the return address:
 *   frame[0..5] = r15,r14,r13,r12,rbx,rbp, frame[6] = return address.
 */

    .text
    .code64

    .global oa_context_switch_asm
    .type oa_context_switch_asm, @function
oa_context_switch_asm:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq (%rsi), %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, @function
oa_context_trampoline:
    movq %r13, %rdi
    call *%r12
1:
    hlt
    jmp 1b
    .size oa_context_trampoline, .-oa_context_trampoline
