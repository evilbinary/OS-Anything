/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32 Xtensa LX6 vector table (VECBASE = 0x40080000).
 * Kernel/level-1 interrupt vector at +0x300 saves the interrupted
 * call0 register file and CSRs, calls exception_entry(frame), then
 * restores and executes rfe.
 */

    .section .vectors, "ax"
    .align 4
    .org 0x300
    .global oa_kernel_vector
    .type oa_kernel_vector, @function
oa_kernel_vector:
    addi a1, a1, -96
    s32i a0, a1, 0
    s32i a2, a1, 8
    s32i a3, a1, 12
    s32i a4, a1, 16
    s32i a5, a1, 20
    s32i a6, a1, 24
    s32i a7, a1, 28
    s32i a8, a1, 32
    s32i a9, a1, 36
    s32i a10, a1, 40
    s32i a11, a1, 44
    s32i a12, a1, 48
    s32i a13, a1, 52
    s32i a14, a1, 56
    s32i a15, a1, 60

    rsr a2, epc1
    s32i a2, a1, 64
    rsr a2, ps
    s32i a2, a1, 68
    rsr a2, sar
    s32i a2, a1, 72
    rsr a2, exccause
    s32i a2, a1, 76
    rsr a2, excvaddr
    s32i a2, a1, 80

    mov a2, a1
    call0 exception_entry
    mov a1, a2

    l32i a2, a1, 64
    wsr a2, epc1
    l32i a2, a1, 68
    wsr a2, ps
    l32i a2, a1, 72
    wsr a2, sar

    l32i a0, a1, 0
    l32i a2, a1, 8
    l32i a3, a1, 12
    l32i a4, a1, 16
    l32i a5, a1, 20
    l32i a6, a1, 24
    l32i a7, a1, 28
    l32i a8, a1, 32
    l32i a9, a1, 36
    l32i a10, a1, 40
    l32i a11, a1, 44
    l32i a12, a1, 48
    l32i a13, a1, 52
    l32i a14, a1, 56
    l32i a15, a1, 60
    addi a1, a1, 96
    rfe
    .size oa_kernel_vector, .-oa_kernel_vector

    .org 0x3c0
    .global oa_double_vector
oa_double_vector:
    j oa_double_vector
    .org 0x400
