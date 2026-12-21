/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * SC8280XP microkernel entry.  The UEFI loader exits Boot Services, flushes
 * the loaded ELF to PoC, disables MMU/caches and branches here with x0
 * pointing at the boot descriptor in loader BSS.  Drop to EL1 if needed,
 * establish a stack, zero BSS and call boot_main(desc).
 */
    .section .text.boot
    .global _start
    .type _start, %function
_start:
    mov x19, x0

    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #3
    b.eq drop_from_el3
    cmp x0, #2
    b.eq drop_from_el2
    b el1_entry

drop_from_el3:
    mov x0, #0
    msr cptr_el3, x0
    mov x0, #(1 << 10)
    msr scr_el3, x0
    isb
    mov x0, #0x3C5
    msr spsr_el3, x0
    adr x0, el1_entry
    msr elr_el3, x0
    isb
    eret

drop_from_el2:
    mov x0, #0
    msr cptr_el2, x0
    mov x0, #(1 << 31)
    msr hcr_el2, x0
    isb
    mov x0, #0x0800
    movk x0, #0x30d0, lsl #16
    msr sctlr_el2, x0
    isb
    mov x0, #0x3C5
    msr spsr_el2, x0
    adr x0, el1_entry
    msr elr_el2, x0
    isb
    eret

el1_entry:
    msr daifset, #0xf
    ldr x0, =__stack_top
    mov sp, x0
    mov x29, xzr

    /* Enable FP/SIMD at EL1 and EL0 access to the generic counter. */
    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    mov x0, #3
    msr cntkctl_el1, x0

    /* Known clean EL1 state: MMU, D-cache and I-cache off. */
    mov x0, #0x0800
    movk x0, #0x30d0, lsl #16
    msr sctlr_el1, x0
    isb

    ldr x0, =__bss_start
    ldr x1, =__bss_end
1:
    cmp x0, x1
    b.hs 2f
    str xzr, [x0], #8
    b 1b
2:
    ic iallu
    dsb sy
    isb

    mov x0, x19
    bl boot_main

3:
    wfi
    b 3b
    .size _start, .-_start
