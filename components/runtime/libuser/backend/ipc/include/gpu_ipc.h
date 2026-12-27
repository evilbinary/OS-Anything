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
#define GPU_IPC_OP_COMP_CAPS 4
#define GPU_IPC_OP_COMP_FILL 5
#define GPU_IPC_OP_COMP_BLIT 6
#define GPU_IPC_OP_COMP_SYNC 7

#define GPU_IPC_INVALID (-22)
#define GPU_IPC_NO_DEVICE (-6)
#define GPU_IPC_NO_MEMORY (-12)

/* Composition argument packing shared by gpu.c and the GPU service. */
#define GPU_IPC_GEOM_PACK(w, h) \
    ((((unsigned long)(unsigned int)(h)) << 32) | \
     (unsigned long)(unsigned int)(w))
#define GPU_IPC_GEOM_WIDTH(v) ((unsigned int)((v) & 0xffffffffUL))
#define GPU_IPC_GEOM_HEIGHT(v) \
    ((unsigned int)(((unsigned long)(v) >> 32) & 0xffffffffUL))
#define GPU_IPC_SF_PACK(stride, fmt) \
    ((((unsigned long)(unsigned int)(fmt)) << 32) | \
     (unsigned long)(unsigned int)(stride))
#define GPU_IPC_SF_STRIDE(v) ((unsigned int)((v) & 0xffffffffUL))
#define GPU_IPC_SF_FORMAT(v) \
    ((unsigned int)(((unsigned long)(v) >> 32) & 0xffffffffUL))
#define GPU_IPC_RECT_PACK(x, y, w, h) \
    (((unsigned long)(x) & 0xffffUL) | \
     (((unsigned long)(y) & 0xffffUL) << 16) | \
     (((unsigned long)(w) & 0xffffUL) << 32) | \
     (((unsigned long)(h) & 0xffffUL) << 48))
#define GPU_IPC_RECT_X(v) ((unsigned int)((v) & 0xffffUL))
#define GPU_IPC_RECT_Y(v) ((unsigned int)(((v) >> 16) & 0xffffUL))
#define GPU_IPC_RECT_W(v) ((unsigned int)(((v) >> 32) & 0xffffUL))
#define GPU_IPC_RECT_H(v) ((unsigned int)(((v) >> 48) & 0xffffUL))
#define GPU_IPC_RECT_MAX 0xffffU

#endif /* OA_GPU_IPC_H */
