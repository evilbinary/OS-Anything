/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * AArch64 collaborative context switch with callee-saved FP/SIMD state.
 * Coop frame: x19-x30 at 0..95, q8-q15 at 96..223, fpcr/fpsr at 224/232.
 */

    .text

    .global oa_context_switch_asm
    .type oa_context_switch_asm, %function
oa_context_switch_asm:
    sub sp, sp, #240
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp q8, q9, [sp, #96]
    stp q10, q11, [sp, #128]
    stp q12, q13, [sp, #160]
    stp q14, q15, [sp, #192]
    mrs x2, fpcr
    str x2, [sp, #224]
    mrs x2, fpsr
    str x2, [sp, #232]

    mov x2, sp
    str x2, [x0, #0]
    ldr x2, [x1, #0]
    mov sp, x2

    ldr x2, [sp, #224]
    msr fpcr, x2
    ldr x2, [sp, #232]
    msr fpsr, x2
    ldp q8, q9, [sp, #96]
    ldp q10, q11, [sp, #128]
    ldp q12, q13, [sp, #160]
    ldp q14, q15, [sp, #192]
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    add sp, sp, #240
    ret
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, %function
oa_context_trampoline:
    mov x0, x20
    blr x19
1:
    wfi
    b 1b
    .size oa_context_trampoline, .-oa_context_trampoline
