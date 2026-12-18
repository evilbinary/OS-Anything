/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Xtensa LX6 call0 collaborative context switch.
 * Coop frame (32 bytes): a0 0, a12 4, a13 8, a14 12, a15 16,
 * padding 20..28.  Saved sp points at a0.
 */

    .section .text, "ax"
    .align 4

    .global oa_context_switch_asm
    .type oa_context_switch_asm, @function
oa_context_switch_asm:
    addi a1, a1, -32
    s32i a0, a1, 0
    s32i a12, a1, 4
    s32i a13, a1, 8
    s32i a14, a1, 12
    s32i a15, a1, 16

    s32i a1, a2, 0
    l32i a1, a3, 0

    l32i a0, a1, 0
    l32i a12, a1, 4
    l32i a13, a1, 8
    l32i a14, a1, 12
    l32i a15, a1, 16
    addi a1, a1, 32
    ret.n
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, @function
oa_context_trampoline:
    rsr a4, ps
    movi a5, -17
    and a4, a4, a5
    wsr a4, ps
    rsync
    mov a2, a13
    callx0 a12
1:
    j 1b
    .size oa_context_trampoline, .-oa_context_trampoline
