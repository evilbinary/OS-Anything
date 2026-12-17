ENTRY(_start)

SECTIONS
{
    . = 0x80200000;

    .text :
    {
        KEEP(*(.text.boot))
        KEEP(*(.text.trap))
        *(.text*)
        *(.rodata*)
    }

    .data :
    {
        *(.data*)
    }

    . = ALIGN(16);
    __bss_start = .;
    .bss :
    {
        *(.bss*)
        *(COMMON)
    }
    . = ALIGN(16);
    __bss_end = .;

    . = ALIGN(16);
    . += 0x10000;
    __stack_top = .;
    . = ALIGN(16);
    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.riscv.attributes)
    }
}
