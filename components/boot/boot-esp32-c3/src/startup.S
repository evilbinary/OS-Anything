/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * ESP32-C3 M-mode RV32IMC entry (QEMU -kernel IRAM or flash app image).
 */

    .section .text.boot, "ax"
    .option norvc
    .global _start
    .type _start, @function
_start:
    la sp, __stack_top
    la t0, __bss_start
    la t1, __bss_end
1:
    bgeu t0, t1, 2f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 1b
2:
    call boot_main
3:
    wfi
    j 3b
    .size _start, .-_start
