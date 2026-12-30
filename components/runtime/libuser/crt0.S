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
    .weak runtime_bootstrap
_start:
    mov x29, #0
    mov x30, #0
    mov x19, x0
    mov x20, x1
    mov x21, x2
    adrp x16, :got:runtime_bootstrap
    ldr x16, [x16, :got_lo12:runtime_bootstrap]
    cbz x16, 2f
    blr x16
2:
    adrp x16, :got:__oa_musl_init
    ldr x16, [x16, :got_lo12:__oa_musl_init]
    cbz x16, 1f
    mov x0, x19
    mov x1, x20
    mov x2, x21
    blr x16
1:
    mov x0, x19
    mov x1, x20
    mov x2, x21
    bl main
    mov x1, x0
    mov x0, #60
    svc #0
1:
    b 1b
#endif
