/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from audio.ipc; do not edit.
 */

#ifndef OA_AUDIO_IPC_DISPATCH_GENERATED_H
#define OA_AUDIO_IPC_DISPATCH_GENERATED_H

static const audio_ipc_op_t g_audio_ipc_dispatch[] = {
    {AUDIO_IPC_OP_ATTACH, op_attach},
    {AUDIO_IPC_OP_INIT, op_init},
    {AUDIO_IPC_OP_POLL, op_poll},
    {AUDIO_IPC_OP_WRITE, op_write},
    {AUDIO_IPC_OP_SET_VOLUME, op_set_volume},
    {AUDIO_IPC_OP_DRAIN, op_drain},
    {AUDIO_IPC_OP_STOP, op_stop},
    {AUDIO_IPC_OP_GET_STATUS, op_get_status},
};

#define AUDIO_IPC_DISPATCH_COUNT \
    (sizeof(g_audio_ipc_dispatch) / sizeof(g_audio_ipc_dispatch[0]))

#endif /* OA_AUDIO_IPC_DISPATCH_GENERATED_H */
