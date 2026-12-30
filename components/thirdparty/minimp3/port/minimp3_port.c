/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * minimp3 portable adapter.  The upstream single-header decoder is pinned in
 * the component third_party archive; this file owns the single implementation
 * translation unit and a small streaming/resampling helper shared by EL0 and
 * host unit tests.
 */

#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3

#include "minimp3_port.h"

#include <string.h>

#define OA_Q32_ONE (1ULL << 32)

static int mp3_stream_flush(oa_mp3_stream_t *stream) {
    if (stream->out_len == 0) {
        return 0;
    }
    if (stream->write(stream->io_ctx, stream->out, stream->out_len) < 0) {
        return -1;
    }
    stream->out_len = 0;
    return 0;
}

static int32_t mp3_interp(int32_t a, int32_t b, uint64_t phase) {
    int32_t frac = (int32_t)(phase >> 16);
    int64_t delta = (int64_t)(b - a) * (int64_t)frac;
    return a + (int32_t)(delta >> 16);
}

static int mp3_stream_emit(oa_mp3_stream_t *stream, int32_t left,
                           int32_t right) {
    if (stream->out_len + 4u > stream->out_cap) {
        if (mp3_stream_flush(stream) < 0) {
            return -1;
        }
    }
    uint16_t l = (uint16_t)(int16_t)left;
    uint16_t r = (uint16_t)(int16_t)right;
    uint8_t *dst = stream->out + stream->out_len;
    dst[0] = (uint8_t)(l & 0xffu);
    dst[1] = (uint8_t)((l >> 8) & 0xffu);
    dst[2] = (uint8_t)(r & 0xffu);
    dst[3] = (uint8_t)((r >> 8) & 0xffu);
    stream->out_len += 4u;
    stream->output_frames++;
    if (stream->out_len >= stream->out_cap) {
        if (mp3_stream_flush(stream) < 0) {
            return -1;
        }
    }
    return 0;
}

static int mp3_stream_feed(oa_mp3_stream_t *stream, int32_t left,
                           int32_t right) {
    if (!stream->have_cur) {
        stream->cur_l = left;
        stream->cur_r = right;
        stream->have_cur = 1;
        return 0;
    }
    while (stream->phase < OA_Q32_ONE) {
        int32_t out_l = mp3_interp(stream->cur_l, left, stream->phase);
        int32_t out_r = mp3_interp(stream->cur_r, right, stream->phase);
        if (mp3_stream_emit(stream, out_l, out_r) < 0) {
            return -1;
        }
        stream->phase += stream->step;
    }
    stream->phase -= OA_Q32_ONE;
    stream->cur_l = left;
    stream->cur_r = right;
    return 0;
}

static int mp3_stream_fill(oa_mp3_stream_t *stream, oa_mp3_stream_read_fn read,
                           void *ctx, unsigned int *len, int *eof) {
    while (*len < OA_MP3_STREAM_BUF_BYTES) {
        unsigned long want = OA_MP3_STREAM_BUF_BYTES - *len;
        long n = read(ctx, stream->input + *len, want);
        if (n < 0) {
            return -1;
        }
        if (n == 0) {
            *eof = 1;
            break;
        }
        if ((unsigned long)n > want) {
            return -1;
        }
        *len += (unsigned int)n;
    }
    return 0;
}

static int mp3_tag_at(const uint8_t *data, const char *tag) {
    return data[0] == (uint8_t)tag[0] && data[1] == (uint8_t)tag[1] &&
           data[2] == (uint8_t)tag[2];
}

int oa_mp3_stream_play(oa_mp3_stream_t *stream,
                       oa_mp3_stream_read_fn read,
                       oa_mp3_stream_write_fn write, void *ctx,
                       uint8_t *out_buf, unsigned int out_cap,
                       unsigned int out_rate, oa_mp3_stream_info_t *info) {
    if (!stream || !read || !write || !out_buf || out_cap < 4u ||
        (out_cap & 3u) != 0u || out_rate == 0u) {
        return -22;
    }
    memset(stream, 0, sizeof(*stream));
    mp3dec_init(&stream->decoder);
    stream->out = out_buf;
    stream->out_cap = out_cap;
    stream->io_ctx = ctx;
    stream->write = write;

    unsigned int in_len = 0;
    unsigned int frames = 0;
    unsigned int rate = 0;
    unsigned int channels = 0;
    int have_rate = 0;
    int eof = 0;

    for (;;) {
        if (!eof && in_len < OA_MP3_STREAM_LOOKAHEAD_BYTES) {
            if (mp3_stream_fill(stream, read, ctx, &in_len, &eof) < 0) {
                return -1;
            }
            if (eof && in_len >= 128u &&
                mp3_tag_at(stream->input + in_len - 128u, "TAG")) {
                in_len -= 128u;
            }
        }
        if (in_len == 0) {
            break;
        }

        mp3dec_frame_info_t frame_info;
        memset(&frame_info, 0, sizeof(frame_info));
        int samples = mp3dec_decode_frame(&stream->decoder, stream->input,
                                          (int)in_len, stream->samples,
                                          &frame_info);
        if (frame_info.frame_bytes <= 0) {
            break;
        }
        unsigned int consumed = (unsigned int)frame_info.frame_bytes;
        if (consumed > in_len) {
            consumed = in_len;
        }
        if (consumed < in_len) {
            memmove(stream->input, stream->input + consumed,
                    in_len - consumed);
        }
        in_len -= consumed;
        if (samples <= 0) {
            continue;
        }
        if (frame_info.hz <= 0 || frame_info.channels <= 0 ||
            frame_info.channels > 2) {
            continue;
        }

        if (!have_rate || rate != (unsigned int)frame_info.hz) {
            rate = (unsigned int)frame_info.hz;
            stream->input_rate = rate;
            stream->step = ((uint64_t)rate << 32) / (uint64_t)out_rate;
            stream->phase = 0;
            stream->have_cur = 0;
            have_rate = 1;
        }
        channels = (unsigned int)frame_info.channels;
        frames++;

        if (channels == 2u) {
            for (int i = 0; i < samples; i++) {
                if (mp3_stream_feed(stream, stream->samples[2 * i],
                                    stream->samples[2 * i + 1]) < 0) {
                    return -1;
                }
            }
        } else {
            for (int i = 0; i < samples; i++) {
                int32_t sample = stream->samples[i];
                if (mp3_stream_feed(stream, sample, sample) < 0) {
                    return -1;
                }
            }
        }
    }

    if (frames == 0) {
        return -2;
    }
    if (stream->have_cur &&
        mp3_stream_feed(stream, stream->cur_l, stream->cur_r) < 0) {
        return -1;
    }
    if (mp3_stream_flush(stream) < 0) {
        return -1;
    }
    if (info) {
        info->sample_rate = rate;
        info->channels = channels;
        info->frames = frames;
        info->output_frames = stream->output_frames;
    }
    return 0;
}
