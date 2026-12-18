/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * RV64 S-mode trap entry.  Trap frame layout/save/restore macros are owned
 * by context.v1 (context_frame_riscv64.inc).
 */

#include "context_frame_riscv64.inc"

    .section .text.trap, "ax"
    .option norvc
    .align 2
    .global trap_vector
trap_vector:
    OA_CONTEXT_SAVE_TRAP
    mv a0, sp
    call exception_entry
    mv sp, a0
    OA_CONTEXT_RESTORE_TRAP
    sret
