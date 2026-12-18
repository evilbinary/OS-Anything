/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Cortex-M collaborative switch.  Frame (40 bytes):
 *   r4,r5,r6,r7,r8,r9,r10,r11,r12,lr/return
 */

    .syntax unified
    .thumb
    .text

    .global oa_context_switch_asm
    .type oa_context_switch_asm, %function
    .thumb_func
oa_context_switch_asm:
    push {r4-r11, r12, lr}
    str sp, [r0]
    ldr sp, [r1]
    pop {r4-r11, r12, pc}
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, %function
    .thumb_func
oa_context_trampoline:
    mov r0, r5
    blx r4
1:
    wfi
    b 1b
    .size oa_context_trampoline, .-oa_context_trampoline
