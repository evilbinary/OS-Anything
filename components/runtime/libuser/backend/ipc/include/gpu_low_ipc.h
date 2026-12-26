/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-26
 *
 * gpu-low.v1 IPC wire constants.  The opcode range is disjoint from gpu.v1
 * because both interfaces are served on MK_EP_GPU.
 */

#ifndef OA_GPU_LOW_IPC_H
#define OA_GPU_LOW_IPC_H

#define GPU_LOW_IPC_OP_CAPS 16
#define GPU_LOW_IPC_OP_BO_IMPORT 17
#define GPU_LOW_IPC_OP_BO_DESTROY 18
#define GPU_LOW_IPC_OP_BO_GPUVA 19
#define GPU_LOW_IPC_OP_SUBMIT 20
#define GPU_LOW_IPC_OP_FENCE_POLL 21
#define GPU_LOW_IPC_OP_FENCE_WAIT 22
#define GPU_LOW_IPC_OP_FENCE_DESTROY 23
#define GPU_LOW_IPC_OP_STATUS 24

#define GPU_LOW_IPC_INVALID (-22)
#define GPU_LOW_IPC_NO_DEVICE (-6)
#define GPU_LOW_IPC_NO_MEMORY (-12)

#endif /* OA_GPU_LOW_IPC_H */
