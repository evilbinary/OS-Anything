/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-02
 *
 * AArch64 EL2 exception vector table and trap frame save/restore.
 * Trap frame layout is owned by exception.el2.v1 (exception_el2.h).
 */

    .section .text
    .balign 0x800
    .global el2_vectors
el2_vectors:
    /* Current EL with SP0 */
    .balign 0x80
    b el2_fatal
    .balign 0x80
    b el2_fatal
    .balign 0x80
    b el2_fatal
    .balign 0x80
    b el2_fatal
    /* Current EL with SPx */
    .balign 0x80
    b el2_current_sync
    .balign 0x80
    b el2_current_irq
    .balign 0x80
    b el2_current_fiq
    .balign 0x80
    b el2_current_serror
    /* Lower EL using AArch64 */
    .balign 0x80
    b el2_lower_sync
    .balign 0x80
    b el2_lower_irq
    .balign 0x80
    b el2_lower_fiq
    .balign 0x80
    b el2_lower_serror
    /* Lower EL using AArch32 */
    .balign 0x80
    b el2_fatal
    .balign 0x80
    b el2_fatal
    .balign 0x80
    b el2_fatal
    .balign 0x80
    b el2_fatal

    .macro EXCEPTION_EL2_SAVE_FRAME
    sub sp, sp, #272
    stp x0, x1, [sp, #0]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    str x30, [sp, #240]
    mrs x0, elr_el2
    mrs x1, spsr_el2
    stp x0, x1, [sp, #248]
    mrs x0, sp_el1
    str x0, [sp, #264]
    .endm

    .macro EXCEPTION_EL2_RESTORE_FRAME
    ldr x0, [sp, #264]
    msr sp_el1, x0
    ldp x0, x1, [sp, #248]
    msr elr_el2, x0
    msr spsr_el2, x1
    ldp x0, x1, [sp, #0]
    ldp x2, x3, [sp, #16]
    ldp x4, x5, [sp, #32]
    ldp x6, x7, [sp, #48]
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    ldp x16, x17, [sp, #128]
    ldp x18, x19, [sp, #144]
    ldp x20, x21, [sp, #160]
    ldp x22, x23, [sp, #176]
    ldp x24, x25, [sp, #192]
    ldp x26, x27, [sp, #208]
    ldp x28, x29, [sp, #224]
    ldr x30, [sp, #240]
    add sp, sp, #272
    eret
    .endm

    .macro EXCEPTION_EL2_ENTRY kind
    EXCEPTION_EL2_SAVE_FRAME
    mov x0, sp
    mov x1, #\kind
    bl exception_el2_dispatch
    mov sp, x0
    EXCEPTION_EL2_RESTORE_FRAME
    .endm

el2_lower_sync:
    EXCEPTION_EL2_ENTRY 0
el2_lower_irq:
    EXCEPTION_EL2_ENTRY 1
el2_lower_fiq:
    EXCEPTION_EL2_ENTRY 2
el2_lower_serror:
    EXCEPTION_EL2_ENTRY 3
el2_current_sync:
    EXCEPTION_EL2_ENTRY 4
el2_current_irq:
    EXCEPTION_EL2_ENTRY 5
el2_current_fiq:
    EXCEPTION_EL2_ENTRY 6
el2_current_serror:
    EXCEPTION_EL2_ENTRY 7
el2_fatal:
    EXCEPTION_EL2_ENTRY 8
