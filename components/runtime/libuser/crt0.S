/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 */

#if defined(__arm__) && !defined(__aarch64__)
    .arm
    .text
    .global _start
    .type _start, %function
_start:
    mov fp, #0
    mov lr, #0
    bl main
    mov r7, #60        /* OA_SYS_EXIT */
    svc #0
1:
    b 1b
    .size _start, .-_start
#else
    .text
    .global _start
    .weak __oa_musl_init
_start:
    mov x29, #0
    mov x30, #0
    adrp x1, :got:__oa_musl_init
    ldr x1, [x1, :got_lo12:__oa_musl_init]
    cbz x1, 1f
    blr x1
1:
    bl main
    mov x1, x0
    mov x0, #60
    svc #0
1:
    b 1b
#endif
