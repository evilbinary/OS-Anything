/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Small freestanding helpers needed by CPython on AArch64 EL0.
 */

#include "Python.h"

/* clang lowers FLT_ROUNDS/__builtin_flt_rounds() to __flt_rounds(), which
 * normally lives in compiler-rt.  OS-Anything EL0 links no compiler-rt. */
int __flt_rounds(void)
{
    return 1;
}
