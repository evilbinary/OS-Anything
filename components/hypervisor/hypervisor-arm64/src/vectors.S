/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2027-01-01
 *
 * EL2 exception vectors and guest entry.
 */

    .section .text
    .balign 0x800
    .global el2_vectors
el2_vectors:
    /* Current EL with SP0 */
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    /* Current EL with SPx */
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    /* Lower EL using AArch64 */
    .balign 0x80
    b el2_lower_sync
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    /* Lower EL using AArch32 */
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected
    .balign 0x80
    b el2_unexpected

    .macro HYP_SAVE_FRAME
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
    .endm

    .macro HYP_RESTORE_FRAME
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

el2_lower_sync:
    HYP_SAVE_FRAME
    mov x0, sp
    bl el2_sync_handler
    HYP_RESTORE_FRAME

el2_unexpected:
    HYP_SAVE_FRAME
    mov x0, sp
    bl el2_unexpected_handler
1:
    wfi
    b 1b

    .global hyp_enter_el1
    .type hyp_enter_el1, %function
/* void hyp_enter_el1(u64 entry, u64 dtb) */
hyp_enter_el1:
    msr elr_el2, x0
    mov x2, #0x3c5
    msr spsr_el2, x2
    mov x0, x1
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    isb
    eret
    .size hyp_enter_el1, .-hyp_enter_el1
