ENTRY(_start)

/*
 * ESP32-C3 flash app layout.  On ESP32-C3 the IROM (0x42000000) and DROM
 * (0x3c000000) windows are aliases of the same 8 MiB cache-MMU linear range,
 * so IDF places .flash.rodata at the next 64 KiB-aligned linear offset after
 * .text.  Mirror that layout here: .text starts at +0x20, .rodata is placed
 * after a NOLOAD gap covering .text size at the same +0x20 page offset.
 */
MEMORY
{
    irom (rx)  : ORIGIN = 0x42000020, LENGTH = 0x300000 - 0x20
    drom (r)   : ORIGIN = 0x3c000020, LENGTH = 0x300000 - 0x20
    ram  (rwx) : ORIGIN = 0x3fc80000, LENGTH = 0x50000
}

SECTIONS
{
    __ram_base = 0x3fc80000;
    __ram_size = 0x50000;

    .text :
    {
        KEEP(*(.text.boot))
        *(.text*)
    } > irom

    .rodata_dummy (NOLOAD) :
    {
        . = ALIGN(16);
        . = . + SIZEOF(.text);
        . = ALIGN(0x10000) + 0x20;
    } > drom

    .rodata :
    {
        *(.rodata*)
        *(.srodata*)
    } > drom

    .data :
    {
        *(.data*)
        *(.sdata*)
    } > ram

    . = ALIGN(16);
    __bss_start = .;
    .bss (NOLOAD) :
    {
        *(.bss*)
        *(.sbss*)
        *(COMMON)
    } > ram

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
