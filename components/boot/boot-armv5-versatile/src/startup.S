/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARMv5 QEMU Versatile/PB entry: SVC mode, stacks, clear BSS, call boot_main.
 */

    .section .text.boot, "ax"
    .arm
    .global _start
    .type _start, %function
_start:
    mrs r0, cpsr
    bic r0, r0, #0x1f
    orr r0, r0, #0x13
    orr r0, r0, #0xc0
    msr cpsr_c, r0

    ldr r0, =__stack_top
    mov sp, r0

    mov r0, #0xd2
    msr cpsr_c, r0
    ldr r0, =__irq_stack_top
    mov sp, r0
    mov r0, #0xd3
    msr cpsr_c, r0

    ldr r0, =__bss_start
    ldr r1, =__bss_end
1:
    cmp r0, r1
    bhs 2f
    mov r2, #0
    str r2, [r0], #4
    b 1b
2:
    bl boot_main
3:
    mcr p15, 0, r0, c7, c0, 4
    b 3b
    .ltorg
    .size _start, .-_start
