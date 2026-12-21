ENTRY(_start)

SECTIONS
{
    /* SC8280XP gaokun3: verified free UEFI conventional window starts at
     * 0xF045E000; the loader reserves 64 MiB at 0xF1000000 before reading
     * kernel.elf.  Must match boot_desc.h SC8280XP_KERNEL_LOAD_ADDR. */
    . = 0xF1000000;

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

    . = ALIGN(8);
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
    __kernel_end = .;
}
