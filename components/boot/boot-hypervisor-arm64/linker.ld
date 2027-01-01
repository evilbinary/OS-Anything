ENTRY(_start)

SECTIONS
{
    . = 0x40000000;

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
        . = ALIGN(4096);
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4096);
        __bss_end = .;
    }

    . = ALIGN(4096);
    . += 0x10000;
    __stack_top = .;
    . = ALIGN(4096);
    __hypervisor_end = .;
}

ASSERT(__hypervisor_end <= 0x40200000, "hypervisor exceeds 2 MiB reserved region")
