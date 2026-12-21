/* OS-Anything AArch64 extended user-space linker script for the upstream
 * Rust NSH runtime (/bin/nsh).
 *
 * The NSH runtime embeds QuickJS, Taffy, the pure-Rust oxc compiler, skrifa
 * and resvg, so it is linked into the extended EL0 code (0x50000000+64MiB)
 * and data (0x54000000+128MiB) windows instead of the legacy 2MiB/1MiB
 * regions.  TLS follows the AArch64 Variant I layout with 64-byte aligned
 * .tdata; nsh_os_shim.c places the runtime TLS block at TPIDR_EL0 + 64.
 */
OUTPUT_FORMAT("elf64-littleaarch64", "elf64-bigaarch64", "elf64-littleaarch64")
OUTPUT_ARCH(aarch64)
ENTRY(_start)

PHDRS
{
  text PT_LOAD FLAGS(5); /* R | X */
  data PT_LOAD FLAGS(6); /* R | W */
  tls  PT_TLS  FLAGS(4); /* R     */
}

SECTIONS
{
  . = 0x50000000;

  .text : ALIGN(16) {
    *(.text.unlikely .text.*_unlikely .text.unlikely.*)
    *(.text.exit .text.exit.*)
    *(.text.startup .text.startup.*)
    *(.text.hot .text.hot.*)
    *(.text .stub .text.* .gnu.linkonce.t.*)
  } :text

  .init : { KEEP(*(.init)) } :text
  .fini : { KEEP(*(.fini)) } :text
  .plt  : { *(.plt) *(.iplt) } :text

  .rodata : ALIGN(16) {
    *(.rodata .rodata.* .gnu.linkonce.r.*)
  } :text

  .eh_frame_hdr : { *(.eh_frame_hdr) } :text
  .eh_frame : ONLY_IF_RO { KEEP(*(.eh_frame)) } :text

  . = 0x54000000;

  /* Thread-local template (64-byte aligned -> TPIDR_EL0 + 64). */
  .tdata : ALIGN(64) {
    PROVIDE_HIDDEN(__ewok_tdata_start = .);
    *(.tdata .tdata.* .gnu.linkonce.td.*)
    PROVIDE_HIDDEN(__ewok_tdata_end = .);
  } :data :tls

  .tbss : ALIGN(64) {
    *(.tbss .tbss.* .gnu.linkonce.tb.*)
    *(.tcommon)
    PROVIDE_HIDDEN(__ewok_tbss_end = .);
  } :data :tls

  .preinit_array : ALIGN(8) {
    PROVIDE_HIDDEN(__preinit_array_start = .);
    KEEP(*(.preinit_array))
    PROVIDE_HIDDEN(__preinit_array_end = .);
  } :data

  .init_array : ALIGN(8) {
    PROVIDE_HIDDEN(__init_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
    KEEP(*(.init_array .ctors))
    PROVIDE_HIDDEN(__init_array_end = .);
  } :data

  .fini_array : ALIGN(8) {
    PROVIDE_HIDDEN(__fini_array_start = .);
    KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*) SORT_BY_INIT_PRIORITY(.dtors.*)))
    KEEP(*(.fini_array .dtors))
    PROVIDE_HIDDEN(__fini_array_end = .);
  } :data

  .data.rel.ro : ALIGN(16) {
    *(.data.rel.ro.local* .gnu.linkonce.d.rel.ro.local.*)
    *(.data.rel.ro .data.rel.ro.* .gnu.linkonce.d.rel.ro.*)
  } :data

  .got : ALIGN(8) { *(.got) *(.igot) } :data
  .got.plt : ALIGN(8) { *(.got.plt) *(.igot.plt) } :data

  .data : ALIGN(16) {
    __data_start = .;
    *(.data .data.* .gnu.linkonce.d.*)
  } :data

  _edata = .;
  PROVIDE(edata = .);

  .bss : ALIGN(16) {
    __bss_start = .;
    __bss_start__ = .;
    *(.dynbss)
    *(.bss .bss.* .gnu.linkonce.b.*)
    *(COMMON)
    . = ALIGN(16);
    _bss_end__ = .;
    __bss_end__ = .;
  } :data

  _end = .;
  __end__ = .;
  PROVIDE(end = .);

  /DISCARD/ : {
    *(.note.GNU-stack)
    *(.gnu_debuglink)
    *(.comment)
  }
}
