/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

ENTRY(_start)

SECTIONS
{
    . = 0x48000000;

    .text :
    {
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
        __eh_frame_start = .;
        KEEP(*(.eh_frame))
        __eh_frame_end = .;
        __eh_frame_hdr_start = .;
        KEEP(*(.eh_frame_hdr))
        __eh_frame_hdr_end = .;
    }

    . = 0x48400000;

    .dynamic :
    {
        __oa_dynamic_start = .;
        KEEP(*(.dynamic))
        __oa_dynamic_end = .;
    }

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
