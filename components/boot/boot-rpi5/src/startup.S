/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Raspberry Pi 5 / BCM2712 firmware entry.  The firmware passes the DTB in
 * x0 and enters at EL2 (or EL1); keep the DTB, drop to EL1, clear BSS and
 * call the generic kernel.
 */
    .section .text.boot
    .global _start
    .type _start, %function
_start:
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
    mov x0, #0
    msr cptr_el3, x0
    /* CPTR_EL2 does not exist if EL2 is not implemented. */
    mrs x0, id_aa64pfr0_el1
    ubfx x0, x0, #8, #4
    cbz x0, 1f
    mov x0, #0
    msr cptr_el2, x0
1:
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
    msr hcr_el2, xzr
    mov x0, #(1 << 31)
    msr hcr_el2, x0
    isb

    /* Firmware may leave EL1 MMU/caches configured; run EL1 with them off
     * until mmu_init() builds the kernel page tables. */
    mov x0, #0x0800
    movk x0, #0x30d0, lsl #16
    msr sctlr_el1, x0
    isb

    /* If the firmware entered EL2 with translation/caches on, clean the
     * loaded kernel image to PoC and clear EL2 M+C before dropping.  Keeping
     * EL2 caches on would hide the image behind a non-listening mapping. */
    mrs x0, sctlr_el2
    tbnz x0, #0, 2f
    tbz x0, #2, 3f
2:
    ldr x2, =_start
    ldr x3, =__kernel_end
2:
    dc civac, x2
    add x2, x2, #64
    cmp x2, x3
    b.lo 2b
    dsb sy
    mrs x0, sctlr_el2
    bic x0, x0, #1
    bic x0, x0, #(1 << 2)
    msr sctlr_el2, x0
    isb
3:
    mov x0, #0x3C5
    msr spsr_el2, x0
    adr x0, el1_entry
    msr elr_el2, x0
    isb
    eret

el1_entry:
    ldr x0, =__stack_top
    mov sp, x0
    mov x29, xzr

    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    isb

    /* Allow EL0 drivers (VFS/SDHCI polling) to read CNTFRQ_EL0 and
     * CNTVCT_EL0: CNTKCTL_EL1.EL0PCTEN | EL0VCTEN. */
    mov x0, #3
    msr cntkctl_el1, x0
    isb

    mov x0, #0x0800
    movk x0, #0x30d0, lsl #16
    msr sctlr_el1, x0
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
