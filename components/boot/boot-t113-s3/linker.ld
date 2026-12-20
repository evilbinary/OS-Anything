ENTRY(_start)

SECTIONS
{
    /* U-Boot's kernel_addr_r is 0x41000000; boot.scr loads firmware.bin there. */
    . = 0x41000000;
    .text :
    {
        KEEP(*(.text.boot))
        . = ALIGN(32);
        KEEP(*(.vectors))
        *(.text*)
        *(.rodata*)
    }

    .data :
    {
        *(.data*)
    }

    . = ALIGN(16384);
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
        *(.ARM.exidx*)
        *(.ARM.attributes)
    }
}
