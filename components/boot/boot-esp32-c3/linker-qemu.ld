ENTRY(_start)

MEMORY
{
    IRAM (rwx) : ORIGIN = 0x4037c000, LENGTH = 0x64000
}

SECTIONS
{
    __ram_base = 0x4037c000;
    __ram_size = 0x64000;

    .text :
    {
        KEEP(*(.text.boot))
        *(.text*)
        *(.rodata*)
    } > IRAM

    .data :
    {
        *(.data*)
        *(.sdata*)
    } > IRAM

    . = ALIGN(16);
    __bss_start = .;
    .bss (NOLOAD) :
    {
        *(.bss*)
        *(.sbss*)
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
        *(.riscv.attributes)
    }
}
