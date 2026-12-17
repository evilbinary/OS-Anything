ENTRY(_start32)

PHDRS
{
    note PT_NOTE FLAGS(4);
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0x00100000;

    .note.XEN :
    {
        KEEP(*(.note.XEN))
    } :note

    .text :
    {
        KEEP(*(.text.boot))
        *(.text*)
        *(.rodata*)
    } :text

    .data :
    {
        *(.data*)
    } :data

    . = ALIGN(4096);
    __bss_start = .;
    .bss :
    {
        *(.bss*)
        *(COMMON)
    } :data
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
        *(.eh_frame*)
        *(.note.GNU-stack)
    }
}
