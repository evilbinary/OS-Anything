/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ARMv7-A collaborative context switch.
 * Coop frame (10 words / 40 bytes, 8-byte aligned):
 *   [0] pad, [1..8] r4-r11, [9] lr.
 */

    .text
    .arm

    .global oa_context_switch_asm
    .type oa_context_switch_asm, %function
oa_context_switch_asm:
    stmdb sp!, {r4-r11, lr}
    sub sp, sp, #4
    str sp, [r0, #0]
    ldr sp, [r1, #0]
    add sp, sp, #4
    ldmia sp!, {r4-r11, lr}
    bx lr
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, %function
oa_context_trampoline:
    mov r0, r5
    blx r4
1:
    wfi
    b 1b
    .size oa_context_trampoline, .-oa_context_trampoline
