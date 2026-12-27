/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Linker script for Mesa-based EL0 apps whose Gallium compiler pulls more
 * code than the legacy 2 MiB code window. Uses the extended code/data regions
 * defined in components/common/include/user_layout.h.
 */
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

  .text :
  {
    *(.text*)
    *(.rodata*)
  } :text

  . = 0x54000000;

  .tdata : ALIGN(64)
  {
    PROVIDE_HIDDEN(__ewok_tdata_start = .);
    *(.tdata .tdata.* .gnu.linkonce.td.*)
    PROVIDE_HIDDEN(__ewok_tdata_end = .);
  } :data :tls

  .tbss : ALIGN(64)
  {
    PROVIDE_HIDDEN(__ewok_tbss_start = .);
    *(.tbss .tbss.* .tcommon)
    PROVIDE_HIDDEN(__ewok_tbss_end = .);
  } :data :tls

  .data :
  {
    *(.data*)
  } :data

  .bss :
  {
    *(.bss*)
    *(COMMON)
  } :data
}
