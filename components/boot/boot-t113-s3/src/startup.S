/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * Allwinner T113-S3 (MangoPi MQ-Dual) U-Boot payload entry.
 *
 * U-Boot's ARM `go` command ORs bit 0 into the entry address and therefore
 * enters Thumb state at _start.  The first bytes are a tiny Thumb stub which
 * switches to the ARM state used by the kernel, followed by the exception
 * vector table (32-byte aligned) and the ARM startup code.
 */

    .section .text.boot, "ax"
    .thumb
    .global _start
    .type _start, %function
_start:
    ldr r0, =_arm_start
    bx r0
    .align 2
    .ltorg

    .arm
_arm_start:
    @ Enter SVC32 with IRQ/FIQ masked.
    mrs r0, cpsr
    bic r1, r0, #0x1f
    orr r1, r1, #0x13
    orr r1, r1, #0xc0
    msr cpsr_c, r1

    @ Enable the Cortex-A7 SMP bit (ACTLR.SMP) for coherent LDREX/STREX.
    mrc p15, 0, r2, c1, c0, 1
    orr r2, r2, #(1 << 6)
    mcr p15, 0, r2, c1, c0, 1
    isb

    @ Clean+invalidate D-cache lines covering the loaded image by MVA so
    @ any dirty U-Boot cache lines are written to DRAM before C=0.
    mrc p15, 0, r4, c0, c0, 1       @ CTR
    lsr r4, r4, #16
    and r4, r4, #0x0f
    mov r5, #4
    mov r6, r5, lsl r4              @ cache line bytes
    sub r7, r6, #1
    ldr r0, =_start
    bic r0, r0, r7
    ldr r1, =__kernel_end
1:
    cmp r0, r1
    bhs 2f
    mcr p15, 0, r0, c7, c14, 1      @ DCIMVAC
    add r0, r0, r6
    b 1b
2:
    dsb
    isb

    @ Invalidate I-cache and TLB, then disable MMU/data cache/I-cache.
    mov r0, #0
    mcr p15, 0, r0, c7, c5, 0       @ ICIALLU
    mcr p15, 0, r0, c8, c7, 0       @ TLBIALL
    mrc p15, 0, r0, c1, c0, 0
    bic r0, r0, #(1 << 0)           @ M
    bic r0, r0, #(1 << 1)           @ A
    bic r0, r0, #(1 << 2)           @ C
    bic r0, r0, #(1 << 12)          @ I
    bic r0, r0, #(1 << 13)          @ V (VBAR selects vectors)
    mcr p15, 0, r0, c1, c0, 0
    dsb
    isb

    ldr r0, =__stack_top
    mov sp, r0
    mov fp, #0

    ldr r0, =__bss_start
    ldr r1, =__bss_end
3:
    cmp r0, r1
    bhs 4f
    mov r2, #0
    str r2, [r0], #4
    b 3b
4:
    bl boot_main
5:
    wfi
    b 5b
    .ltorg
    .size _start, .-_start
