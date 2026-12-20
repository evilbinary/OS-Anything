/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * ARMv7-A secondary CPU entry.  Reached from the platform reset/soft-entry
 * mechanism with MMU and caches off.  Sets up SVC mode, enables the Cortex-A7
 * SMP bit, computes the CPU id from MPIDR and switches to the per-CPU stack.
 */

    .section .text.smp_entry, "ax"
    .arm
    .align 2
    .global oa_smp_secondary_entry
    .type oa_smp_secondary_entry, %function
oa_smp_secondary_entry:
    @ Enter SVC32 with IRQ/FIQ masked.
    mrs r0, cpsr
    bic r0, r0, #0x1f
    orr r0, r0, #0x13
    orr r0, r0, #0xc0
    msr cpsr_c, r0

    @ Enable Cortex-A7 SMP bit (ACTLR.SMP) on this core.
    mrc p15, 0, r0, c1, c0, 1
    orr r0, r0, #(1 << 6)
    mcr p15, 0, r0, c1, c0, 1
    dsb
    isb

    @ cpu = MPIDR[1:0] (matches cpu_id()).
    mrc p15, 0, r0, c0, c0, 5
    and r0, r0, #3

    @ sp = &g_stacks[cpu][0] + 16384
    ldr r1, =g_stacks
    add r2, r0, #1
    mov r2, r2, lsl #14
    add sp, r1, r2
    b smp_secondary_main
    .ltorg
    .size oa_smp_secondary_entry, .-oa_smp_secondary_entry
