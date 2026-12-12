/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 *
 * RK3568 Z96A U-Boot payload entry.
 *
 * U-Boot typically enters the payload at EL2 (or EL1).  OS-Anything's kernel
 * runs at EL1, so drop EL2/EL3 to EL1 first, then set the boot stack, disable
 * MMU/caches, clear BSS and call kernel_main().
 */
    .section .text.boot
    .global _start
    .type _start, %function
_start:
    /* U-Boot passes the DTB pointer in x0; preserve it before clobbering. */
    adrp x9, oa_boot_dtb
    str x0, [x9, :lo12:oa_boot_dtb]

    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #3
    b.eq drop_from_el3
    cmp x0, #2
    b.eq drop_from_el2
    b el1_entry

drop_from_el3:
    /* U-Boot normally leaves EL3, but keep a safe path for completeness. */
    mov x0, #(1 << 10)          /* SCR_EL3.RW: lower EL is AArch64 */
    msr scr_el3, x0
    mov x0, #0x3C5              /* EL1h, DAIF masked */
    msr spsr_el3, x0
    adr x0, el1_entry
    msr elr_el3, x0
    isb
    eret

drop_from_el2:
    mov x0, #(1 << 31)          /* HCR_EL2.RW: EL1 is AArch64 */
    msr hcr_el2, x0
    msr cptr_el2, xzr           /* no FP/SIMD traps */
    mov x0, #0x3C5              /* EL1h, DAIF masked */
    msr spsr_el2, x0
    adr x0, el1_entry
    msr elr_el2, x0
    isb
    eret

el1_entry:
    ldr x0, =__stack_top
    mov sp, x0
    mov x29, xzr

    /* FP/SIMD enabled at EL1; the kernel is compiled with -mgeneral-regs-only. */
    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    isb

    /* Disable MMU/caches.  Keep the RES1 bits U-Boot/ARM expects. */
    mov x0, #0x0800
    movk x0, #0x30d0, lsl #16
    msr sctlr_el1, x0
    isb

    /* Drop any dirty U-Boot cache lines covering our image before writing BSS. */
    ldr x0, =_start
    ldr x1, =__kernel_end
1:
    cmp x0, x1
    b.hs 2f
    dc civac, x0
    add x0, x0, #64
    b 1b
2:
    dsb sy
    isb

    ldr x0, =__bss_start
    ldr x1, =__bss_end
3:
    cmp x0, x1
    b.hs 4f
    str xzr, [x0], #8
    b 3b
4:
    ic iallu
    dsb sy
    isb

    bl boot_main

3:
    wfi
    b 3b
    .size _start, .-_start

    .data
    .balign 8
    .global oa_boot_dtb
oa_boot_dtb:
    .quad 0
