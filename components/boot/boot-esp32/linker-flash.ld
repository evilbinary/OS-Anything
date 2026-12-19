ENTRY(_start)

/*
 * Classic ESP32 flash app layout (ESP-IDF compatible):
 *   DROM  0x3f400020  .rodata (flash mapped)
 *   IROM  0x400d0020  .text   (flash mapped, entry point)
 *   IRAM  0x40080000  interrupt vectors
 *   DRAM  0x3ffb0000  .data/.bss/DMA buffers/stack
 */
MEMORY
{
    irom (rx)  : ORIGIN = 0x400d0020, LENGTH = 0x0f0000
    drom (r)   : ORIGIN = 0x3f400020, LENGTH = 0x0f0000
    iram (rwx) : ORIGIN = 0x40080000, LENGTH = 0x20000
    dram (rw)  : ORIGIN = 0x3ffb0000, LENGTH = 0x2c000
}

SECTIONS
{
    .iram :
    {
        KEEP(*(.vectors))
    } > iram

    .text :
    {
        *(.literal .literal.*)
        . = ALIGN(4);
        KEEP(*(.text.boot))
        *(.text*)
    } > irom

    .rodata :
    {
        *(.rodata*)
        *(.srodata*)
    } > drom

    .data :
    {
        *(.data*)
        *(.sdata*)
    } > dram

    . = ALIGN(16);
    __bss_start = .;
    .bss (NOLOAD) :
    {
        *(.bss*)
        *(.sbss*)
        *(COMMON)
    } > dram

    . = ALIGN(16);
    __bss_end = .;

    . = ALIGN(16);
    . += 0x4000;
    __stack_top = .;

    . = ALIGN(16);
    __kernel_end = .;

    __ram_base = 0x3ffb0000;
    __ram_size = 0x2c000;

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.xtensa.info)
        *(.xtensa.attributes)
    }
}
