/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * AArch64 exception vector table.  Trap frame layout and save/restore
 * sequence are owned by context.v1 (context_frame_arm64.inc).
 */

#include "context_frame_arm64.inc"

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
    ventry svc_common              /* 0x400 EL0 sync */
    ventry irq_common              /* 0x480 EL0 irq */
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
    OA_CONTEXT_SAVE_FRAME
    mov x0, sp
    bl exception_entry
    mov sp, x0
    OA_CONTEXT_RESTORE_FRAME
    eret

svc_common:
    OA_CONTEXT_SAVE_FRAME
    mov x0, sp
    bl sync_entry
    mov sp, x0
    OA_CONTEXT_RESTORE_FRAME
    eret

    .global exception_resume
exception_resume:
    mov sp, x0
    OA_CONTEXT_RESTORE_FRAME
    eret
