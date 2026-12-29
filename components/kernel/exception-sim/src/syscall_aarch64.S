/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * AArch64 user syscall bridge wrapper and fork continuation restore.
 */

#if defined(__aarch64__) || defined(_M_ARM64)

#if defined(__APPLE__)
#define SIM_SYM(name) _##name
#else
#define SIM_SYM(name) name
#endif

    .text

    .globl SIM_SYM(sim_syscall_enter)
    .p2align 2
SIM_SYM(sim_syscall_enter):
    sub sp, sp, #256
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
    add x9, sp, #256
    str x9, [sp, #248]
    mov x0, sp
    bl SIM_SYM(sim_syscall_entry_c)
    mov x16, x0
    ldr x18, [sp, #144]
    ldr x19, [sp, #152]
    ldr x20, [sp, #160]
    ldr x21, [sp, #168]
    ldr x22, [sp, #176]
    ldr x23, [sp, #184]
    ldr x24, [sp, #192]
    ldr x25, [sp, #200]
    ldr x26, [sp, #208]
    ldr x27, [sp, #216]
    ldr x28, [sp, #224]
    ldr x29, [sp, #232]
    ldr x30, [sp, #240]
    ldr x17, [sp, #248]
    mov sp, x17
    mov x0, x16
    ret

    .globl SIM_SYM(sim_user_resume)
    .p2align 2
SIM_SYM(sim_user_resume):
    mov x16, x0
    ldr x17, [x16, #248]
    ldr x1, [x16, #8]
    ldr x2, [x16, #16]
    ldr x3, [x16, #24]
    ldr x4, [x16, #32]
    ldr x5, [x16, #40]
    ldr x6, [x16, #48]
    ldr x7, [x16, #56]
    ldr x8, [x16, #64]
    ldr x9, [x16, #72]
    ldr x10, [x16, #80]
    ldr x11, [x16, #88]
    ldr x12, [x16, #96]
    ldr x13, [x16, #104]
    ldr x14, [x16, #112]
    ldr x15, [x16, #120]
    ldr x18, [x16, #144]
    ldr x19, [x16, #152]
    ldr x20, [x16, #160]
    ldr x21, [x16, #168]
    ldr x22, [x16, #176]
    ldr x23, [x16, #184]
    ldr x24, [x16, #192]
    ldr x25, [x16, #200]
    ldr x26, [x16, #208]
    ldr x27, [x16, #216]
    ldr x28, [x16, #224]
    ldr x29, [x16, #232]
    ldr x30, [x16, #240]
    mov sp, x17
    mov x0, xzr
    ret

#endif
