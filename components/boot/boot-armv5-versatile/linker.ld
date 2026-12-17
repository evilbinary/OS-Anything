ENTRY(_start)

SECTIONS
{
    . = 0x00000000;
    .vectors :
    {
        KEEP(*(.vectors))
    }


    . = 0x00010000;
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

    . = ALIGN(16384);
    __bss_start = .;
    .bss :
    {
        *(.bss*)
        *(COMMON)
    }
    . = ALIGN(8);
    __bss_end = .;

    . = ALIGN(16);
    . += 0x10000;
    __stack_top = .;
    . = ALIGN(16);
    . += 0x4000;
    __irq_stack_top = .;
    . = ALIGN(16);
    __kernel_end = .;

    /DISCARD/ :
    {
        *(.ARM.exidx*)
        *(.ARM.attributes)
    }
}
