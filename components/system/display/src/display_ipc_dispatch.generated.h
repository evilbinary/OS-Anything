/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from display.ipc; do not edit.
 */

#ifndef OA_DISPLAY_IPC_DISPATCH_GENERATED_H
#define OA_DISPLAY_IPC_DISPATCH_GENERATED_H

static const display_ipc_op_t g_display_ipc_dispatch[] = {
    {DISPLAY_IPC_OP_OPEN, op_open},
    {DISPLAY_IPC_OP_CLOSE, op_close},
    {DISPLAY_IPC_OP_INFO, op_info},
    {DISPLAY_IPC_OP_SET_MODE, op_set_mode},
    {DISPLAY_IPC_OP_FILL, op_fill},
    {DISPLAY_IPC_OP_FLUSH, op_flush},
    {DISPLAY_IPC_OP_FILL_RECT, op_fill_rect},
    {DISPLAY_IPC_OP_FLUSH_RECT, op_flush_rect},
};

#define DISPLAY_IPC_DISPATCH_COUNT \
    (sizeof(g_display_ipc_dispatch) / sizeof(g_display_ipc_dispatch[0]))

#endif /* OA_DISPLAY_IPC_DISPATCH_GENERATED_H */
