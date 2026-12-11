/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

    .text

    .global oa_context_switch_asm
    .type oa_context_switch_asm, %function
oa_context_switch_asm:
    sub sp, sp, #160
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]

    mov x2, sp
    str x2, [x0, #0]
    ldr x2, [x1, #0]
    mov sp, x2

    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #160
    ret
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, %function
oa_context_trampoline:
    mov x0, x20
    blr x19
1:
    b 1b
    .size oa_context_trampoline, .-oa_context_trampoline
