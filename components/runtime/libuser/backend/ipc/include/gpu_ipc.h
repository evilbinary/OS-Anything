/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu.v1 IPC wire constants.  Callers use the function-call API in gpu.h;
 * gpu.c dispatches either to a direct driver ops table or to these IPC ops.
 */

#ifndef OA_GPU_IPC_H
#define OA_GPU_IPC_H

#define GPU_IPC_NAME_MAX 16UL

#define GPU_IPC_OP_OPEN 1
#define GPU_IPC_OP_CLOSE 2
#define GPU_IPC_OP_INFO 3

#define GPU_IPC_INVALID (-22)
#define GPU_IPC_NO_DEVICE (-6)
#define GPU_IPC_NO_MEMORY (-12)

#endif /* OA_GPU_IPC_H */
