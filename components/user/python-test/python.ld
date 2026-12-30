/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * AArch64 EL0 linker script for a minimal static CPython interpreter.
 * Code/rodata uses the extended code window (0x50000000, 64 MiB) and
 * data/bss (including the 96 MiB musl heap arena) uses the extended data
 * window (0x54000000, 128 MiB).
 */
OUTPUT_FORMAT("elf64-littleaarch64", "elf64-bigaarch64", "elf64-littleaarch64")
OUTPUT_ARCH(aarch64)
ENTRY(_start)

PHDRS
{
  text PT_LOAD FLAGS(5); /* R | X */
  data PT_LOAD FLAGS(6); /* R | W */
}

SECTIONS
{
    . = 0x50000000;

    .text : ALIGN(16) {
        *(.text .text.* .gnu.linkonce.t.*)
    } :text

    .rodata : ALIGN(16) {
        *(.rodata .rodata.* .gnu.linkonce.r.*)
        *(.eh_frame)
    } :text

    . = 0x54000000;

    .data.rel.ro : ALIGN(16) {
        *(.data.rel.ro .data.rel.ro.*)
    } :data

    .got : ALIGN(8) {
        *(.got .got.* .igot .igot.*)
    } :data

    .data : ALIGN(16) {
        __data_start = .;
        *(.data .data.* .gnu.linkonce.d.*)
        *(.sdata .sdata.*)
    } :data

    .bss : ALIGN(16) {
        __bss_start = .;
        *(.bss .bss.* .gnu.linkonce.b.*)
        *(.sbss .sbss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    } :data

    _end = .;
    PROVIDE(end = .);

    /DISCARD/ : {
        *(.comment)
        *(.note.GNU-stack)
        *(.note.*)
        *(.gnu_debuglink)
    }
}
