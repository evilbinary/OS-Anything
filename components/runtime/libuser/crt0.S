/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

    .text
    .global _start
_start:
    mov x29, #0
    mov x30, #0
    bl main
    mov x1, x0
    mov x0, #60
    svc #0
1:
    b 1b
