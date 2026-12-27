/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from gpu.ipc; do not edit.
 */

#ifndef OA_GPU_IPC_DISPATCH_GENERATED_H
#define OA_GPU_IPC_DISPATCH_GENERATED_H

static const gpu_ipc_op_t g_gpu_ipc_dispatch[] = {
    {GPU_IPC_OP_OPEN, op_open},
    {GPU_IPC_OP_CLOSE, op_close},
    {GPU_IPC_OP_INFO, op_info},
    {GPU_IPC_OP_COMP_CAPS, op_comp_caps},
    {GPU_IPC_OP_COMP_FILL, op_comp_fill},
    {GPU_IPC_OP_COMP_BLIT, op_comp_blit},
    {GPU_IPC_OP_COMP_SYNC, op_comp_sync},
};

#define GPU_IPC_DISPATCH_COUNT \
    (sizeof(g_gpu_ipc_dispatch) / sizeof(g_gpu_ipc_dispatch[0]))

#endif /* OA_GPU_IPC_DISPATCH_GENERATED_H */
