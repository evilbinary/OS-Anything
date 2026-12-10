/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

    .macro ventry target
    b \target
    .balign 128
    .endm

    .text
    .balign 2048
    .global vector_table
vector_table:
    ventry default_exception       /* 0x000 EL1t sync */
    ventry default_exception       /* 0x080 EL1t irq */
    ventry default_exception       /* 0x100 EL1t fiq */
    ventry default_exception       /* 0x180 EL1t serr */
    ventry default_exception       /* 0x200 EL1h sync */
    ventry irq_common              /* 0x280 EL1h irq */
    ventry default_exception       /* 0x300 EL1h fiq */
    ventry default_exception       /* 0x380 EL1h serr */
    ventry default_exception       /* 0x400 EL0 sync */
    ventry default_exception       /* 0x480 EL0 irq */
    ventry default_exception       /* 0x500 EL0 fiq */
    ventry default_exception       /* 0x580 EL0 serr */
    ventry default_exception       /* 0x600 EL0 32-bit sync */
    ventry default_exception       /* 0x680 EL0 32-bit irq */
    ventry default_exception       /* 0x700 EL0 32-bit fiq */
    ventry default_exception       /* 0x780 EL0 32-bit serr */

default_exception:
1:
    wfi
    b 1b

irq_common:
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
    mrs x0, elr_el1
    str x0, [sp, #248]
    mrs x0, spsr_el1
    str x0, [sp, #256]

    mov x0, sp
    bl exception_entry
    mov sp, x0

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
    ldr x1, [sp, #248]
    msr elr_el1, x1
    ldr x1, [sp, #256]
    msr spsr_el1, x1
    add sp, sp, #272
    eret

    .global exception_resume
exception_resume:
    mov sp, x0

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
    ldr x1, [sp, #248]
    msr elr_el1, x1
    ldr x1, [sp, #256]
    msr spsr_el1, x1
    add sp, sp, #272
    eret
