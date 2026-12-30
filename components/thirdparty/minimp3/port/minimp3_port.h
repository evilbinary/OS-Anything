/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * OS-Anything streaming adapter for the pinned upstream minimp3 decoder.
 * The input callback returns MP3 bytes (0 for EOF, negative on error); the
 * output callback receives 48 kHz stereo S16_LE PCM periods and returns 0 on
 * success or a negative error code.
 */

#ifndef OA_MINIMP3_PORT_H
#define OA_MINIMP3_PORT_H

#include <stdint.h>

#include "minimp3.h"

#define OA_MP3_STREAM_BUF_BYTES (24u * 1024u)
#define OA_MP3_STREAM_LOOKAHEAD_BYTES (16u * 1024u)
#define OA_MP3_STREAM_OUT_RATE 48000u

typedef long (*oa_mp3_stream_read_fn)(void *ctx, void *buf, unsigned long len);
typedef int (*oa_mp3_stream_write_fn)(void *ctx, const void *pcm,
                                      unsigned int len);

typedef struct oa_mp3_stream {
    mp3dec_t decoder;
    uint8_t input[OA_MP3_STREAM_BUF_BYTES];
    int16_t samples[MINIMP3_MAX_SAMPLES_PER_FRAME];
    uint8_t *out;
    unsigned int out_cap;
    unsigned int out_len;
    void *io_ctx;
    oa_mp3_stream_write_fn write;
    uint64_t step;
    uint64_t phase;
    int32_t cur_l;
    int32_t cur_r;
    unsigned int input_rate;
    unsigned int output_frames;
    int have_cur;
} oa_mp3_stream_t;

typedef struct oa_mp3_stream_info {
    unsigned int sample_rate;
    unsigned int channels;
    unsigned int frames;
    unsigned int output_frames;
} oa_mp3_stream_info_t;

/*
 * Decode MP3 frames from read() and resample them to out_rate stereo S16_LE.
 * out_buf is a caller-provided staging buffer of out_cap bytes (4-byte
 * aligned length, at least 4 bytes).  ID3v1 tails are stripped at EOF.
 * Returns 0 on success, -22 on invalid arguments, -1 on I/O or write error,
 * and -2 when no MP3 frame could be decoded.
 */
int oa_mp3_stream_play(oa_mp3_stream_t *stream,
                       oa_mp3_stream_read_fn read,
                       oa_mp3_stream_write_fn write,
                       void *ctx,
                       uint8_t *out_buf,
                       unsigned int out_cap,
                       unsigned int out_rate,
                       oa_mp3_stream_info_t *info);

#endif /* OA_MINIMP3_PORT_H */
