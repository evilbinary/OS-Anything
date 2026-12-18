/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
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
    ventry svc_common              /* 0x200 EL1h sync */
    ventry irq_common              /* 0x280 EL1h irq */
    ventry default_exception       /* 0x300 EL1h fiq */
    ventry default_exception       /* 0x380 EL1h serr */
    ventry svc_common               /* 0x400 EL0 sync */
    ventry irq_common               /* 0x480 EL0 irq */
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

    .macro SAVE_FRAME
    sub sp, sp, #800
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
    mrs x0, sp_el0
    str x0, [sp, #264]
    stp q0, q1, [sp, #272]
    stp q2, q3, [sp, #304]
    stp q4, q5, [sp, #336]
    stp q6, q7, [sp, #368]
    stp q8, q9, [sp, #400]
    stp q10, q11, [sp, #432]
    stp q12, q13, [sp, #464]
    stp q14, q15, [sp, #496]
    stp q16, q17, [sp, #528]
    stp q18, q19, [sp, #560]
    stp q20, q21, [sp, #592]
    stp q22, q23, [sp, #624]
    stp q24, q25, [sp, #656]
    stp q26, q27, [sp, #688]
    stp q28, q29, [sp, #720]
    stp q30, q31, [sp, #752]
    mrs x0, fpcr
    str x0, [sp, #784]
    mrs x0, fpsr
    str x0, [sp, #792]
    .endm

    .macro RESTORE_FRAME
    ldp q0, q1, [sp, #272]
    ldp q2, q3, [sp, #304]
    ldp q4, q5, [sp, #336]
    ldp q6, q7, [sp, #368]
    ldp q8, q9, [sp, #400]
    ldp q10, q11, [sp, #432]
    ldp q12, q13, [sp, #464]
    ldp q14, q15, [sp, #496]
    ldp q16, q17, [sp, #528]
    ldp q18, q19, [sp, #560]
    ldp q20, q21, [sp, #592]
    ldp q22, q23, [sp, #624]
    ldp q24, q25, [sp, #656]
    ldp q26, q27, [sp, #688]
    ldp q28, q29, [sp, #720]
    ldp q30, q31, [sp, #752]
    ldr x1, [sp, #784]
    msr fpcr, x1
    ldr x1, [sp, #792]
    msr fpsr, x1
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
    ldr x1, [sp, #264]
    msr sp_el0, x1
    ldr x1, [sp, #248]
    msr elr_el1, x1
    ldr x1, [sp, #256]
    msr spsr_el1, x1
    /* x1 was scratch for the system registers; restore the user value. */
    ldr x1, [sp, #8]
    add sp, sp, #800
    .endm

irq_common:
    SAVE_FRAME
    mov x0, sp
    bl exception_entry
    mov sp, x0
    RESTORE_FRAME
    eret

svc_common:
    SAVE_FRAME
    mov x0, sp
    bl sync_entry
    mov sp, x0
    RESTORE_FRAME
    eret

    .global exception_resume
exception_resume:
    mov sp, x0
    RESTORE_FRAME
    eret
