/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-01
 *
 * QEMU virt AArch64 EL2 entry: preserve DTB, set EL2 stack, clear BSS,
 * then jump to hypervisor_main(dtb).
 */
    .section .text.boot
    .global _start
    .type _start, %function
_start:
    /* Keep QEMU's DTB pointer in x19 across BSS clearing. */
    mov x19, x0

    /* EL2 must use SP_EL2. */
    msr spsel, #1
    ldr x0, =__stack_top
    mov sp, x0

    /* Clear BSS. */
    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:
    cmp x0, x1
    b.hs 2f
    str xzr, [x0], #8
    b 1b
2:
    mov x0, x19
    bl hypervisor_main

3:
    wfi
    b 3b
    .size _start, .-_start
