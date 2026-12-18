/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * QEMU esp32 -kernel ELF entry (call0 ABI, all code/data in IRAM).
 */

    .section .literal, "a"
    .align 4
.Lstack_top:
    .word __stack_top
.Lbss_start:
    .word __bss_start
.Lbss_end:
    .word __bss_end
.Lvecbase:
    .word 0x40080000

    .section .text.boot, "ax"
    .align 4
    .global _start
    .type _start, @function
_start:
    l32r a0, .Lstack_top
    mov sp, a0

    l32r a0, .Lvecbase
    wsr a0, vecbase
    rsync

    movi a2, 0
    wsr a2, ps
    rsync

    l32r a0, .Lbss_start
    l32r a3, .Lbss_end
1:
    bgeu a0, a3, 2f
    s32i a2, a0, 0
    addi a0, a0, 4
    j 1b
2:
    call0 boot_main
3:
    j 3b
    .size _start, .-_start
