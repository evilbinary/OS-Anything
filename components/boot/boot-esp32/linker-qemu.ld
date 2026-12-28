ENTRY(_start)

MEMORY
{
    IRAM (rwx) : ORIGIN = 0x40080000, LENGTH = 0x40000
}

SECTIONS
{
    __ram_base = 0x3ffb0000;
    __ram_size = 0x2c000;

    .vectors 0x40080000 :
    {
        KEEP(*(.vectors))
    } > IRAM

    .text :
    {
        *(.literal .literal.*)
        . = ALIGN(4);
        KEEP(*(.text.boot))
        *(.text*)
        *(.rodata*)
    } > IRAM

    .data :
    {
        *(.data*)
    } > IRAM

    . = ALIGN(16);
    __bss_start = .;
    .bss (NOLOAD) :
    {
        *(.bss*)
        *(COMMON)
    } > IRAM

    . = ALIGN(16);
    __bss_end = .;

    . = ALIGN(16);
    . += 0x4000;
    __stack_top = .;

    . = ALIGN(16);
    __kernel_end = .;

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.xtensa.info)
        *(.xtensa.attributes)
    }
}
