/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * QEMU q35 x86-64 PVH boot entry.  QEMU enters this ELF at _start32 in
 * 32-bit protected mode with paging off.  We install a small GDT, clear BSS,
 * build a temporary 1 GiB identity map using 2 MiB pages, enter long mode and
 * call boot_main in C.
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

    lgdt gdt64_desc

    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    movl $__stack_top, %esp

    /* Clear BSS (includes the bootstrap page tables below). */
    movl $__bss_start, %edi
    movl $__bss_end, %ecx
    subl %edi, %ecx
    shrl $2, %ecx
    xorl %eax, %eax
    rep stosl

    /* PML4[0] -> PDPT; PDPT[0] -> PD; PD[0..511] = 2 MiB identity pages. */
    movl $bootstrap_pml4, %edi
    movl $bootstrap_pdpt, %eax
    orl $3, %eax
    movl %eax, (%edi)

    movl $bootstrap_pdpt, %edi
    movl $bootstrap_pd, %eax
    orl $3, %eax
    movl %eax, (%edi)

    movl $bootstrap_pd, %edi
    xorl %ecx, %ecx
    xorl %eax, %eax
1:
    movl %eax, %edx
    orl $0x83, %edx
    movl %edx, (%edi, %ecx, 8)
    addl $0x200000, %eax
    incl %ecx
    cmpl $512, %ecx
    jb 1b

    /* PAE + SSE support (OSFXSR/OSXMMEXCPT). */
    movl %cr4, %eax
    orl $((1 << 5) | (1 << 9) | (1 << 10)), %eax
    movl %eax, %cr4

    /* EFER.LME = 1. */
    movl $0xC0000080, %ecx
    rdmsr
    orl $(1 << 8), %eax
    wrmsr

    movl $bootstrap_pml4, %eax
    movl %eax, %cr3

    /* CR0.PG | CR0.MP. */
    movl %cr0, %eax
    orl $0x80000002, %eax
    movl %eax, %cr0

    /* Far jump into 64-bit code segment 0x08. */
    .byte 0xEA
    .long long_mode_entry
    .word 0x08

    .code64
long_mode_entry:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw %ax, %fs
    movw %ax, %gs

    leaq __stack_top(%rip), %rsp
    call boot_main
2:
    hlt
    jmp 2b
    .size _start32, .-_start32

    .section .rodata, "a"
    .align 8
gdt64:
    .quad 0
    .quad 0x00AF9A000000FFFF
    .quad 0x00CF92000000FFFF
gdt64_desc:
    .word (gdt64_desc - gdt64) - 1
    .long gdt64
    .long 0

    .section .bss.bootstrap, "aw", @nobits
    .align 4096
bootstrap_pml4:
    .zero 4096
bootstrap_pdpt:
    .zero 4096
bootstrap_pd:
    .zero 4096
