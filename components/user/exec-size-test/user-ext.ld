/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

ENTRY(_start)

SECTIONS
{
    . = 0x50000000;

    .text :
    {
        *(.text*)
        *(.rodata*)
    }

    . = 0x54000000;

    .data :
    {
        *(.data*)
    }

    .bss :
    {
        *(.bss*)
        *(COMMON)
    }
}
