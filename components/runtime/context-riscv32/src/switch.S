/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * RISC-V 32 (RV32IMC) collaborative context switch.
 * Coop frame (64 bytes): ra 0, s0 4, s1 8, s2..s11 12..48,
 * padding 52..60.  Saved sp points at ra.
 */

    .section .text, "ax"
    .option norvc

    .global oa_context_switch_asm
    .type oa_context_switch_asm, @function
oa_context_switch_asm:
    addi sp, sp, -64
    sw ra, 0(sp)
    sw s0, 4(sp)
    sw s1, 8(sp)
    sw s2, 12(sp)
    sw s3, 16(sp)
    sw s4, 20(sp)
    sw s5, 24(sp)
    sw s6, 28(sp)
    sw s7, 32(sp)
    sw s8, 36(sp)
    sw s9, 40(sp)
    sw s10, 44(sp)
    sw s11, 48(sp)

    sw sp, 0(a0)
    lw sp, 0(a1)

    lw ra, 0(sp)
    lw s0, 4(sp)
    lw s1, 8(sp)
    lw s2, 12(sp)
    lw s3, 16(sp)
    lw s4, 20(sp)
    lw s5, 24(sp)
    lw s6, 28(sp)
    lw s7, 32(sp)
    lw s8, 36(sp)
    lw s9, 40(sp)
    lw s10, 44(sp)
    lw s11, 48(sp)
    addi sp, sp, 64
    ret
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, @function
oa_context_trampoline:
    li t0, 8
    csrs mstatus, t0
    mv a0, s1
    jalr ra, s0, 0
1:
    wfi
    j 1b
    .size oa_context_trampoline, .-oa_context_trampoline
