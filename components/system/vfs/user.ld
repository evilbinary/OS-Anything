/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * VFS service linker script: use the full 2 MiB EL0 data window
 * (0x48400000..0x48600000) because the ramfs arena + snapshot exceed the
 * legacy 1 MiB half-window.
 */

ENTRY(_start)

SECTIONS
{
    . = 0x48000000;

    .text :
    {
        *(.text*)
        *(.rodata*)
    }

    . = 0x48400000;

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
