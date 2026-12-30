/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from camera.ipc; do not edit.
 */

#ifndef OA_CAMERA_IPC_DISPATCH_GENERATED_H
#define OA_CAMERA_IPC_DISPATCH_GENERATED_H

static const camera_ipc_op_t g_camera_ipc_dispatch[] = {
    {CAMERA_IPC_OP_ATTACH, op_attach},
    {CAMERA_IPC_OP_INIT, op_init},
    {CAMERA_IPC_OP_GET_STATUS, op_get_status},
    {CAMERA_IPC_OP_SET_STREAMING, op_set_streaming},
    {CAMERA_IPC_OP_CAPTURE_RAW10, op_capture_raw10},
    {CAMERA_IPC_OP_SET_PARAM, op_set_param},
};

#define CAMERA_IPC_DISPATCH_COUNT \
    (sizeof(g_camera_ipc_dispatch) / sizeof(g_camera_ipc_dispatch[0]))

#endif /* OA_CAMERA_IPC_DISPATCH_GENERATED_H */
