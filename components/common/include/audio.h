/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * audio.v1 public ABI for PCM playback devices.
 */

#ifndef OA_AUDIO_H
#define OA_AUDIO_H

#define AUDIO_PERIOD_BYTES 8192u
#define AUDIO_BUFFER_BYTES 65536u

typedef struct audio_status {
    unsigned int stage;
    unsigned int ready;
    unsigned int failed;
    unsigned int sample_rate;
    unsigned int channels;
    unsigned int bits;
    unsigned int period_bytes;
    unsigned int buffer_bytes;
    unsigned int submitted;
    unsigned int completed;
    unsigned int queued;
    unsigned int volume;
    int error;
    char stage_name[40];
    char last_error[48];
} audio_status_t;

/* Initialise the playback driver state machine.  Returns 0 on acceptance. */
int audio_init(void);

/* Advance the bring-up and playback state machine.
 * Returns 1 while bringing up, 0 when the PCM sink is ready, negative on
 * fatal failure. */
int audio_poll(void);

/* Queue one PCM period (48 kHz, stereo, S16_LE, 4-byte aligned, at most
 * AUDIO_PERIOD_BYTES bytes).  Returns accepted byte count, 0 when the ring
 * is full or the sink is not ready, or a negative error on invalid input. */
int audio_write(const void *pcm, unsigned int bytes);

/* Set software volume 0..100 percent for subsequent periods. */
int audio_set_volume(unsigned int percent);

/* 1: all queued periods completed and pipeline drained; 2: still active;
 * 3: failed or not ready. */
int audio_drain(void);

/* Mute the speaker and stop streaming; returns 0 when muted. */
int audio_stop(void);

/* Snapshot current driver status. */
int audio_get_status(audio_status_t *out);

#endif /* OA_AUDIO_H */
