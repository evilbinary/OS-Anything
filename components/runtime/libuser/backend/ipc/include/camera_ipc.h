/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * camera.v1 IPC wire protocol.  Each client shares one 2 MiB page with the
 * camera service: status sits at offset 0 and the RAW10 frame at offset 4096.
 */

#ifndef OA_CAMERA_IPC_H
#define OA_CAMERA_IPC_H

#define CAMERA_IPC_MAGIC 0x43414D01UL
#define CAMERA_IPC_VERSION 1UL
#define CAMERA_IPC_SHM_SIZE 0x00200000UL
#define CAMERA_IPC_SHM_VA 0x4f800000UL
#define CAMERA_IPC_STATUS_OFFSET 0UL
#define CAMERA_IPC_STATUS_MAX 512UL
#define CAMERA_IPC_FRAME_OFFSET 4096UL
#define CAMERA_IPC_FRAME_CAP (CAMERA_IPC_SHM_SIZE - CAMERA_IPC_FRAME_OFFSET)

#define CAMERA_IPC_OP_ATTACH 1
#define CAMERA_IPC_OP_INIT 2
#define CAMERA_IPC_OP_GET_STATUS 3
#define CAMERA_IPC_OP_SET_STREAMING 4
#define CAMERA_IPC_OP_CAPTURE_RAW10 5
#define CAMERA_IPC_OP_SET_PARAM 6

#define CAMERA_IPC_INVALID (-22)
#define CAMERA_IPC_NO_CLIENT (-2)
#define CAMERA_IPC_NO_DEVICE (-6)
#define CAMERA_IPC_NO_MEMORY (-12)

#endif /* OA_CAMERA_IPC_H */
