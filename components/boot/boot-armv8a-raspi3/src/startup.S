/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU raspi3b (BCM2837, Cortex-A53 ARMv8-A) AArch64 entry: park secondary
 * cores, drop EL3/EL2 to EL1, set stack, clear BSS and call boot_main.
 */

    .section .text.boot, "ax"
    .global _start
    .type _start, %function
_start:
    mrs x0, mpidr_el1
    and x0, x0, #0xff
    cbnz x0, park

    ldr x0, =__stack_top
    mov sp, x0

    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #3
    b.eq drop_el3
    cmp x0, #2
    b.eq drop_el2
    b el1_setup

drop_el3:
    mov x0, #(1 << 10)          /* SCR_EL3.RW: lower ELs are AArch64 */
    msr scr_el3, x0
    mov x0, #0
    msr cptr_el3, x0
    /* If EL2 exists, clear CPTR_EL2 so EL1 FP/SIMD is not trapped. */
    mrs x0, id_aa64pfr0_el1
    ubfx x0, x0, #8, #4
    cbz x0, 1f
    mov x0, #0
    msr cptr_el2, x0
1:
    isb
    mov x0, #0x3c5              /* EL1h, DAIF masked */
    msr spsr_el3, x0
    adr x0, el1_setup
    msr elr_el3, x0
    eret

drop_el2:
    mov x0, #(1 << 31)          /* HCR_EL2.RW: EL1 is AArch64 */
    msr hcr_el2, x0
    mov x0, #0
    msr cptr_el2, x0
    isb
    mov x0, #0x3c5              /* EL1h, DAIF masked */
    msr spsr_el2, x0
    adr x0, el1_setup
    msr elr_el2, x0
    eret

el1_setup:
    ldr x0, =__stack_top
    mov sp, x0
    mov x0, #(3 << 20)          /* CPACR_EL1.FPEN = 0b11 */
    msr cpacr_el1, x0
    isb

    /* Ensure MMU, caches and alignment checks are off before C code. */
    mrs x0, sctlr_el1
    bic x0, x0, #(1 << 0)
    bic x0, x0, #(1 << 1)
    bic x0, x0, #(1 << 2)
    bic x0, x0, #(1 << 12)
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
    bl boot_main
3:
    wfi
    b 3b

park:
    wfe
    b park
    .size _start, .-_start
