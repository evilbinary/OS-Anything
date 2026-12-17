/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU riscv64 virt entry (OpenSBI default firmware enters S-mode at
 * 0x80200000 with a0=hartid, a1=dtb).  Only hart 0 runs; others park.
 */

    .section .text.boot, "ax"
    .option norvc
    .global _start
    .type _start, @function
_start:
    mv tp, a0
    bnez a0, park

    la sp, __stack_top

    li t0, 2
    csrc sstatus, t0

    la t0, __bss_start
    la t1, __bss_end
1:
    bgeu t0, t1, 2f
    sd zero, 0(t0)
    addi t0, t0, 8
    j 1b
2:
    call boot_main
3:
    wfi
    j 3b

park:
    wfi
    j park
    .size _start, .-_start
