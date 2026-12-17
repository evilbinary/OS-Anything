/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU pc x86 PVH boot entry.  QEMU enters this ELF at _start32 in 32-bit
 * protected mode with paging off.  Install a flat GDT, clear BSS and call
 * boot_main; the kernel's mmu component enables paging later.
 */

    .section .note.XEN, "a", @note
    .align 4
    .long 4
    .long 4
    .long 18
    .asciz "Xen"
    .align 4
    .long _start32

    .section .text.boot, "ax"
    .code32
    .global _start32
    .type _start32, @function
_start32:
    cli
    cld

    lgdt gdt_desc
    .byte 0xEA
    .long gdt_loaded
    .word 0x08

gdt_loaded:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    movl $__stack_top, %esp

    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    shrl $2, %ecx
    xorl %eax, %eax
    rep stosl

    call boot_main
1:
    hlt
    jmp 1b
    .size _start32, .-_start32

    .section .rodata, "a"
    .align 8
gdt:
    .quad 0
    .quad 0x00CF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt_desc:
    .word (gdt_desc - gdt) - 1
    .long gdt
