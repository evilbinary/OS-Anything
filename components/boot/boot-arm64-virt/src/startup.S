/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

/* QEMU virt AArch64 entry: set stack, clear BSS, call kernel_main. */
    .section .text.boot
    .global _start
    .type _start, %function
_start:
    adrp x9, oa_boot_dtb
    str x0, [x9, :lo12:oa_boot_dtb]

    ldr x0, =__stack_top
    mov sp, x0

    /* Enable FP/SIMD for EL0 and EL1 (CPACR_EL1.FPEN = 0b11). */
    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    isb

    /* Allow unaligned normal-memory accesses (SCTLR_EL1.A = 0). */
    mrs x0, sctlr_el1
    bic x0, x0, #(1 << 1)
    msr sctlr_el1, x0
    isb

    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:
    cmp x0, x1
    b.hs 2f
    str xzr, [x0], #8
    b 1b
2:
    bl boot_main

3:
    wfi
    b 3b
    .size _start, .-_start

    .data
    .balign 8
    .global oa_boot_dtb
oa_boot_dtb:
    .quad 0
