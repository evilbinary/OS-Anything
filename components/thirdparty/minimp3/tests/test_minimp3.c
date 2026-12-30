/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * Host unit test for the pinned minimp3 port: decodes synthetic MPEG frames
 * directly and through the streaming/resampling adapter.
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "minimp3_port.h"

static void make_stereo_frame(uint8_t *frame, unsigned int size) {
    memset(frame, 0, size);
    /* MPEG-1 Layer III, 128 kbps, 44.1 kHz, joint stereo, no padding. */
    frame[0] = 0xffu;
    frame[1] = 0xfbu;
    frame[2] = 0x90u;
    frame[3] = 0x64u;
}

static void make_mono_frame(uint8_t *frame, unsigned int size) {
    memset(frame, 0, size);
    /* MPEG-2 Layer III, 128 kbps, 24 kHz, mono, no padding. */
    frame[0] = 0xffu;
    frame[1] = 0xf3u;
    frame[2] = 0xc4u;
    frame[3] = 0xc0u;
}

static int test_direct_decode(void) {
    static mp3dec_t dec;
    static int16_t pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
    uint8_t frames[12 * 417];
    for (unsigned int i = 0; i < 12; i++) {
        make_stereo_frame(frames + i * 417, 417);
    }
    mp3dec_init(&dec);
    unsigned int offset = 0;
    unsigned int total = 0;
    while (offset < sizeof(frames)) {
        mp3dec_frame_info_t info;
        memset(&info, 0, sizeof(info));
        int samples = mp3dec_decode_frame(&dec, frames + offset,
                                          (int)(sizeof(frames) - offset), pcm,
                                          &info);
        if (samples != 1152 || info.frame_bytes != 417 || info.hz != 44100 ||
            info.channels != 2 || info.layer != 3) {
            return 1;
        }
        for (unsigned int i = 0; i < 2304; i++) {
            if (pcm[i] != 0) {
                return 1;
            }
        }
        offset += (unsigned int)info.frame_bytes;
        total++;
    }
    if (total != 12) {
        return 1;
    }

    uint8_t mono[8 * 384];
    for (unsigned int i = 0; i < 8; i++) {
        make_mono_frame(mono + i * 384, 384);
    }
    mp3dec_init(&dec);
    mp3dec_frame_info_t info;
    memset(&info, 0, sizeof(info));
    int samples = mp3dec_decode_frame(&dec, mono, (int)sizeof(mono), pcm,
                                      &info);
    if (samples != 576 || info.frame_bytes != 384 || info.hz != 24000 ||
        info.channels != 1 || info.layer != 3) {
        return 1;
    }
    return 0;
}

typedef struct {
    const uint8_t *data;
    unsigned long size;
    unsigned long pos;
    unsigned long max_chunk;
} mem_reader_t;

typedef struct {
    unsigned long bytes;
    unsigned int chunks;
    unsigned int bad;
} collect_writer_t;

typedef struct {
    mem_reader_t reader;
    collect_writer_t writer;
} stream_ctx_t;

static long mem_read(void *ctx, void *buf, unsigned long len) {
    mem_reader_t *reader = &((stream_ctx_t *)ctx)->reader;
    if (reader->pos >= reader->size) {
        return 0;
    }
    unsigned long left = reader->size - reader->pos;
    if (len > left) {
        len = left;
    }
    if (reader->max_chunk && len > reader->max_chunk) {
        len = reader->max_chunk;
    }
    memcpy(buf, reader->data + reader->pos, len);
    reader->pos += len;
    return (long)len;
}

static int mem_write(void *ctx, const void *pcm, unsigned int len) {
    collect_writer_t *writer = &((stream_ctx_t *)ctx)->writer;
    const uint8_t *bytes = (const uint8_t *)pcm;
    if (len == 0 || (len & 3u) != 0) {
        writer->bad = 1;
    }
    for (unsigned int i = 0; i < len; i++) {
        if (bytes[i] != 0) {
            writer->bad = 1;
        }
    }
    writer->bytes += len;
    writer->chunks++;
    return 0;
}

static int test_stream_playback(void) {
    static uint8_t stream_bytes[100 * 417 + 128];
    static oa_mp3_stream_t stream;
    static uint8_t out_buf[1000];
    for (unsigned int i = 0; i < 100; i++) {
        make_stereo_frame(stream_bytes + i * 417, 417);
    }
    memset(stream_bytes + 100 * 417, 0, 128);
    memcpy(stream_bytes + 100 * 417, "TAG", 3);

    stream_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.reader.data = stream_bytes;
    ctx.reader.size = sizeof(stream_bytes);
    ctx.reader.max_chunk = 777;
    oa_mp3_stream_info_t info;
    memset(&info, 0, sizeof(info));
    int rc = oa_mp3_stream_play(&stream, mem_read, mem_write, &ctx,
                                out_buf, sizeof(out_buf), 48000u, &info);
    if (rc != 0 || ctx.writer.bad || info.sample_rate != 44100 ||
        info.channels != 2 || info.frames != 100 ||
        info.output_frames == 0 ||
        ctx.writer.bytes != info.output_frames * 4u ||
        ctx.writer.chunks == 0) {
        return 1;
    }
    /* 100 * 1152 input frames at 44.1 kHz resampled to 48 kHz. */
    uint64_t expected =
        ((uint64_t)100u * 1152u * 48000u) / 44100u;
    if ((uint64_t)info.output_frames + 16u < expected ||
        (uint64_t)info.output_frames > expected + 16u) {
        return 1;
    }
    return 0;
}

static int test_mono_resample(void) {
    static uint8_t stream_bytes[30 * 384];
    static oa_mp3_stream_t stream;
    static uint8_t out_buf[256];
    for (unsigned int i = 0; i < 30; i++) {
        make_mono_frame(stream_bytes + i * 384, 384);
    }
    stream_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.reader.data = stream_bytes;
    ctx.reader.size = sizeof(stream_bytes);
    oa_mp3_stream_info_t info;
    memset(&info, 0, sizeof(info));
    int rc = oa_mp3_stream_play(&stream, mem_read, mem_write, &ctx,
                                out_buf, sizeof(out_buf), 48000u, &info);
    if (rc != 0 || ctx.writer.bad || info.sample_rate != 24000 ||
        info.channels != 1 || info.frames != 30 ||
        ctx.writer.bytes != info.output_frames * 4u) {
        return 1;
    }
    uint64_t expected = 30u * 576u * 2u;
    if ((uint64_t)info.output_frames + 16u < expected ||
        (uint64_t)info.output_frames > expected + 16u) {
        return 1;
    }
    return 0;
}

static int test_invalid_stream(void) {
    static const uint8_t garbage[200] = {1};
    static oa_mp3_stream_t stream;
    static uint8_t out_buf[64];
    stream_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.reader.data = garbage;
    ctx.reader.size = sizeof(garbage);
    int rc = oa_mp3_stream_play(&stream, mem_read, mem_write, &ctx,
                                out_buf, sizeof(out_buf), 48000u, 0);
    return rc < 0 ? 0 : 1;
}

int main(void) {
    int failed = 0;
    int rc = test_direct_decode();
    printf("[minimp3-test] direct %s\n", rc ? "fail" : "ok");
    failed |= rc;
    rc = test_stream_playback();
    printf("[minimp3-test] stream %s\n", rc ? "fail" : "ok");
    failed |= rc;
    rc = test_mono_resample();
    printf("[minimp3-test] mono %s\n", rc ? "fail" : "ok");
    failed |= rc;
    rc = test_invalid_stream();
    printf("[minimp3-test] invalid %s\n", rc ? "fail" : "ok");
    failed |= rc;
    if (failed) {
        printf("[minimp3-test] failed\n");
        return 1;
    }
    printf("[minimp3-test] ok\n");
    return 0;
}
