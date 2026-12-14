ENTRY(_start)

SECTIONS
{
    /* Pi5 firmware loads kernel8.img at 0x80000. */
    . = 0x80000;

    .text :
    {
        KEEP(*(.text.boot))
        *(.text*)
        *(.rodata*)
    }

    .data :
    {
        *(.data*)
    }

    .bss :
    {
        . = ALIGN(8);
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(8);
        __bss_end = .;
    }

    . = ALIGN(16);
    . += 0x10000;
    __stack_top = .;
    . = ALIGN(16);
    __kernel_end = .;
}
