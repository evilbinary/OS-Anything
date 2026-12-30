/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * audio.v1 IPC wire protocol.  Each client shares one 16 KiB page with the
 * sound service: the status snapshot and PCM period travel through offsets in
 * the page while scalar arguments/results use the IPC message words.
 */

#ifndef OA_AUDIO_IPC_H
#define OA_AUDIO_IPC_H

#define AUDIO_IPC_MAGIC 0x41554401UL
#define AUDIO_IPC_VERSION 1UL
#define AUDIO_IPC_SHM_SIZE 16384UL
#define AUDIO_IPC_SHM_VA 0x48760000UL
#define AUDIO_IPC_STATUS_OFFSET 0UL
#define AUDIO_IPC_STATUS_MAX 256UL
#define AUDIO_IPC_PCM_OFFSET 512UL
#define AUDIO_IPC_PCM_MAX 8192UL

#define AUDIO_IPC_OP_ATTACH 1
#define AUDIO_IPC_OP_INIT 2
#define AUDIO_IPC_OP_POLL 3
#define AUDIO_IPC_OP_WRITE 4
#define AUDIO_IPC_OP_SET_VOLUME 5
#define AUDIO_IPC_OP_DRAIN 6
#define AUDIO_IPC_OP_STOP 7
#define AUDIO_IPC_OP_GET_STATUS 8

#define AUDIO_IPC_INVALID (-22)
#define AUDIO_IPC_NO_CLIENT (-2)
#define AUDIO_IPC_NO_DEVICE (-6)
#define AUDIO_IPC_NO_MEMORY (-12)

#endif /* OA_AUDIO_IPC_H */
