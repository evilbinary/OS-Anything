/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 audio service core interface.  The process main under system/sound owns
 * the generated endpoint and request loop; this library manages per-client
 * SHM sessions and audio.v1 request dispatch.
 */

#ifndef OA_AUDIO_SERVICE_H
#define OA_AUDIO_SERVICE_H

int audio_service_init(void);
int audio_service_poll(void);
int audio_service_handle(void *msg);

#endif /* OA_AUDIO_SERVICE_H */
