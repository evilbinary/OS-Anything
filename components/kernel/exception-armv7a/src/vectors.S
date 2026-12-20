/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ARMv7-A exception vectors and USR/SVC trap-frame entry/exit.
 *
 * Trap frame on the task's SVC-mode kernel stack (20 words / 80 bytes):
 *   0..12  r0-r12
 *   13     r13 (sp_usr for USR frames, interrupted sp_svc for SVC frames)
 *   14     r14 (lr_usr for USR frames, interrupted lr_svc for SVC frames)
 *   15     pc
 *   16     cpsr
 *   17..19 reserved (alignment)
 *
 * The vector table is installed through VBAR (SCTLR.V=0) by exception_init().
 * IRQ/ABT/UND handlers stash r0/lr/spsr on a tiny per-mode scratch area and
 * switch to SVC mode, then save the full frame on the current task's kernel
 * stack.  Dispatchers return the frame to resume; armv7_restore_frame()
 * restores either a USR or SVC frame.
 */

    .equ F_SP,   13 * 4
    .equ F_LR,   14 * 4
    .equ F_PC,   15 * 4
    .equ F_CPSR, 16 * 4
    .equ FRAME_SIZE, 80

    .section .vectors, "ax"
    .arm
    .align 5
    .global vector_table
vector_table:
    b reset_vector
    b und_vector
    b svc_vector
    b pabt_vector
    b dabt_vector
    b reserved_vector
    b irq_vector
    b fiq_vector

    .text
    .arm
    .align 5

reset_vector:
    b _start

reserved_vector:
fiq_vector:
1:
    wfi
    b 1b

/* SVC from user mode (USR): hardware uses SVC stack (task kernel stack top). */
svc_vector:
    sub sp, sp, #FRAME_SIZE
    stmib sp, {r1-r12}
    str r0, [sp, #0]
    str lr, [sp, #F_PC]
    mrs r0, spsr
    str r0, [sp, #F_CPSR]
    add r0, sp, #F_PC
    stmdb r0, {sp, lr}^
    mov r0, sp
    bl exception_sync_svc
    b armv7_restore_frame
    .ltorg

/*
 * Common exception-mode stub for IRQ/ABT/UND.  Each CPU stores its own
 * scratch-top pointer in TPIDRPRW (exception_cpu_init), so SMP CPUs never
 * share exception scratch state.  Saves r0, corrected LR and SPSR, switches
 * to SVC mode and jumps to <name>_usr_entry or <name>_svc_entry with r0
 * pointing at the scratch.  r1-r12 are left untouched.
 */
.macro OA_VECTOR_STUB name, correction
\name\()_vector:
    mrc p15, 0, sp, c13, c0, 4  @ per-CPU scratch top (TPIDRPRW)
    .if \correction
    sub lr, lr, #\correction
    .endif
    stmdb sp, {r0, lr}          @ [sp-8]=r0, [sp-4]=pc, sp unchanged
    mrs r0, spsr                @ saved previous CPSR
    str r0, [sp, #-12]          @ [sp-12]=cpsr, [sp-8]=r0, [sp-4]=pc
    mrs lr, cpsr
    bic lr, lr, #0x1f
    orr lr, lr, #0x13
    msr spsr_cxsf, lr           @ return mode for movs pc
    and r0, r0, #0x0f
    cmp r0, #3
    beq 9f
    ldr lr, =\name\()_usr_entry
    b 8f
9:
    ldr lr, =\name\()_svc_entry
8:
    sub r0, sp, #12             @ scratch pointer
    movs pc, lr                 @ switch to SVC mode
    .ltorg
.endm

.macro OA_SAVE_USR_FRAME
    @ SVC mode, r0 = scratch {cpsr,r0,pc}, r1-r12 = user regs
    sub sp, sp, #FRAME_SIZE
    stmib sp, {r1-r12}
    ldr r1, [r0, #4]
    str r1, [sp, #0]
    ldr r1, [r0, #8]
    str r1, [sp, #F_PC]
    ldr r1, [r0, #0]
    str r1, [sp, #F_CPSR]
    add r0, sp, #F_PC
    stmdb r0, {sp, lr}^         @ user sp/lr -> frame[13]/[14]
    mov r0, sp
.endm

.macro OA_SAVE_SVC_FRAME
    @ SVC mode, r0 = scratch, r1-r12/sp/lr = interrupted SVC context
    sub sp, sp, #FRAME_SIZE
    stmib sp, {r1-r12}
    ldr r1, [r0, #4]
    str r1, [sp, #0]
    ldr r1, [r0, #8]
    str r1, [sp, #F_PC]
    ldr r1, [r0, #0]
    str r1, [sp, #F_CPSR]
    add r1, sp, #FRAME_SIZE
    str r1, [sp, #F_SP]
    str lr, [sp, #F_LR]
    mov r0, sp
.endm

OA_VECTOR_STUB irq, 4

irq_usr_entry:
    OA_SAVE_USR_FRAME
    bl irq_entry
    b armv7_restore_frame

irq_svc_entry:
    OA_SAVE_SVC_FRAME
    bl irq_entry
    b armv7_restore_frame

OA_VECTOR_STUB dabt, 8

dabt_usr_entry:
    OA_SAVE_USR_FRAME
    bl exception_sync_dabt
    b armv7_restore_frame

dabt_svc_entry:
    OA_SAVE_SVC_FRAME
    bl exception_sync_dabt
    b armv7_restore_frame

OA_VECTOR_STUB pabt, 4

pabt_usr_entry:
    OA_SAVE_USR_FRAME
    bl exception_sync_pabt
    b armv7_restore_frame

pabt_svc_entry:
    OA_SAVE_SVC_FRAME
    bl exception_sync_pabt
    b armv7_restore_frame

OA_VECTOR_STUB und, 4

und_usr_entry:
    OA_SAVE_USR_FRAME
    bl exception_sync_und
    b armv7_restore_frame

und_svc_entry:
    OA_SAVE_SVC_FRAME
    bl exception_sync_und
    b armv7_restore_frame

/*
 * Restore r0 = frame pointer.  Runs in SVC mode with IRQs masked.
 * SVC/SYS frames restore current-mode registers and CPSR via LDM^ with PC.
 * USR frames load user r0-r14 with LDM^ and return with movs pc, lr.
 */
    .align 2
    .global armv7_restore_frame
    .type armv7_restore_frame, %function
armv7_restore_frame:
    ldr r1, [r0, #F_CPSR]
    and r2, r1, #0x1f
    cmp r2, #0x10
    beq 1f
    mov sp, r0
    msr spsr_cxsf, r1
    ldmia sp, {r0-pc}^
    b .
1:
    mov sp, r0
    ldr lr, [sp, #F_PC]
    msr spsr_cxsf, r1
    ldmia sp, {r0-r14}^
    add sp, sp, #FRAME_SIZE
    movs pc, lr
    .size armv7_restore_frame, .-armv7_restore_frame
    .ltorg

    .global exception_resume
    .type exception_resume, %function
exception_resume:
    b armv7_restore_frame
    .size exception_resume, .-exception_resume

/*
 * Set the current CPU's TPIDRPRW to its 16-byte exception scratch top.
 * Called from exception_init() on every CPU before exceptions are enabled.
 */
    .global exception_cpu_init
    .type exception_cpu_init, %function
exception_cpu_init:
    mrc p15, 0, r1, c0, c0, 5   @ MPIDR
    and r1, r1, #3
    lsl r1, r1, #4              @ cpu * 16 bytes
    ldr r2, =armv7_exc_scratch
    add r2, r2, r1
    add r2, r2, #16             @ scratch top
    mcr p15, 0, r2, c13, c0, 4  @ TPIDRPRW = per-CPU scratch top
    isb
    bx lr
    .size exception_cpu_init, .-exception_cpu_init
    .ltorg

    .section .bss
    .align 4
armv7_exc_scratch:
    .space 64                   @ 4 CPUs x 16-byte scratch slots
