/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * RISC-V 64 collaborative context switch with callee-saved FP state.
 * Coop frame (208 bytes): ra 0, s0-s11 8..96, fs0-fs11 104..192,
 * fcsr 200.
 */

    .section .text, "ax"
    .option norvc

    .global oa_context_switch_asm
    .type oa_context_switch_asm, @function
oa_context_switch_asm:
    addi sp, sp, -208
    sd ra, 0(sp)
    sd s0, 8(sp)
    sd s1, 16(sp)
    sd s2, 24(sp)
    sd s3, 32(sp)
    sd s4, 40(sp)
    sd s5, 48(sp)
    sd s6, 56(sp)
    sd s7, 64(sp)
    sd s8, 72(sp)
    sd s9, 80(sp)
    sd s10, 88(sp)
    sd s11, 96(sp)
    fsd fs0, 104(sp)
    fsd fs1, 112(sp)
    fsd fs2, 120(sp)
    fsd fs3, 128(sp)
    fsd fs4, 136(sp)
    fsd fs5, 144(sp)
    fsd fs6, 152(sp)
    fsd fs7, 160(sp)
    fsd fs8, 168(sp)
    fsd fs9, 176(sp)
    fsd fs10, 184(sp)
    fsd fs11, 192(sp)
    frcsr t0
    sd t0, 200(sp)

    mv t0, sp
    sd t0, 0(a0)
    ld t0, 0(a1)
    mv sp, t0

    ld t0, 200(sp)
    fscsr t0
    fld fs0, 104(sp)
    fld fs1, 112(sp)
    fld fs2, 120(sp)
    fld fs3, 128(sp)
    fld fs4, 136(sp)
    fld fs5, 144(sp)
    fld fs6, 152(sp)
    fld fs7, 160(sp)
    fld fs8, 168(sp)
    fld fs9, 176(sp)
    fld fs10, 184(sp)
    fld fs11, 192(sp)
    ld ra, 0(sp)
    ld s0, 8(sp)
    ld s1, 16(sp)
    ld s2, 24(sp)
    ld s3, 32(sp)
    ld s4, 40(sp)
    ld s5, 48(sp)
    ld s6, 56(sp)
    ld s7, 64(sp)
    ld s8, 72(sp)
    ld s9, 80(sp)
    ld s10, 88(sp)
    ld s11, 96(sp)
    addi sp, sp, 208
    ret
    .size oa_context_switch_asm, .-oa_context_switch_asm

    .global oa_context_trampoline
    .type oa_context_trampoline, @function
oa_context_trampoline:
    mv a0, s1
    jalr ra, s0, 0
1:
    wfi
    j 1b
    .size oa_context_trampoline, .-oa_context_trampoline
