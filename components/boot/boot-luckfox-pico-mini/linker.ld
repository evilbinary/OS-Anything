ENTRY(_start)

SECTIONS
{
    /* U-Boot loads firmware.bin here and runs `go 0x02000000`. */
    . = 0x02000000;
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
