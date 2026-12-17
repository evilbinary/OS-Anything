/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * ARMv7-A exception vector table and IRQ entry.  The vector table is linked
 * at 0x00000000 (low vectors); exception_init() clears SCTLR.V.
 */

    .section .vectors, "ax"
    .arm
    .align 5
    .global vector_table
vector_table:
    b _start
    b default_exception
    b default_exception
    b default_exception
    b default_exception
    b default_exception
    b irq_handler_arm
    b default_exception

    .text
    .arm
    .global default_exception
default_exception:
    b default_exception

    .global irq_handler_arm
irq_handler_arm:
    sub lr, lr, #4
    stmfd sp!, {r0-r12, lr}
    mov r0, sp
    bl exception_entry
    ldmfd sp!, {r0-r12, pc}^
