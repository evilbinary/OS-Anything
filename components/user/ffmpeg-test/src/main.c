/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * FFmpeg 4.4.3 complete static runtime smoke test for EL0:
 *  - API/codec/demuxer/muxer/protocol tables
 *  - WAV demux + PCM_S16LE decode
 *  - libswresample mono 8 kHz -> stereo 16 kHz
 *  - libswscale RGB24 -> YUV420P
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/channel_layout.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>

#define WAV_SAMPLES 160
#define WAV_RATE 8000

static void put_le16(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xffU);
    p[1] = (unsigned char)((v >> 8) & 0xffU);
}

static void put_le32(unsigned char *p, unsigned int v) {
    p[0] = (unsigned char)(v & 0xffU);
    p[1] = (unsigned char)((v >> 8) & 0xffU);
    p[2] = (unsigned char)((v >> 16) & 0xffU);
    p[3] = (unsigned char)((v >> 24) & 0xffU);
}

static int write_wav(const char *path, int16_t *samples_out) {
    unsigned char header[44];
    unsigned char data[WAV_SAMPLES * 2];
    memcpy(header + 0, "RIFF", 4);
    put_le32(header + 4, 36U + sizeof(data));
    memcpy(header + 8, "WAVE", 4);
    memcpy(header + 12, "fmt ", 4);
    put_le32(header + 16, 16);
    put_le16(header + 20, 1);
    put_le16(header + 22, 1);
    put_le32(header + 24, WAV_RATE);
    put_le32(header + 28, WAV_RATE * 2U);
    put_le16(header + 32, 2);
    put_le16(header + 34, 16);
    memcpy(header + 36, "data", 4);
    put_le32(header + 40, sizeof(data));
    for (int i = 0; i < WAV_SAMPLES; i++) {
        int16_t sample = (int16_t)(i * 64 - 5120);
        samples_out[i] = sample;
        put_le16(data + i * 2, (unsigned int)(uint16_t)sample);
    }
    FILE *f = fopen(path, "wb");
    if (!f) {
        return 0;
    }
    size_t wr = fwrite(header, 1, sizeof(header), f);
    wr += fwrite(data, 1, sizeof(data), f);
    int closed = fclose(f);
    return wr == sizeof(header) + sizeof(data) && closed == 0;
}

static int test_tables(void) {
    void *opaque = NULL;
    int codecs = 0;
    while (av_codec_iterate(&opaque)) {
        codecs++;
    }
    const enum AVCodecID need_dec[] = {
        AV_CODEC_ID_H264, AV_CODEC_ID_HEVC, AV_CODEC_ID_MPEG4,
        AV_CODEC_ID_MP3, AV_CODEC_ID_AAC, AV_CODEC_ID_FLAC,
        AV_CODEC_ID_OPUS, AV_CODEC_ID_VORBIS, AV_CODEC_ID_VP8,
        AV_CODEC_ID_VP9, AV_CODEC_ID_AV1, AV_CODEC_ID_MJPEG,
        AV_CODEC_ID_PCM_S16LE,
    };
    if (codecs < 500) {
        printf("[ffmpeg-test] codecs count %d\n", codecs);
        return 0;
    }
    for (size_t i = 0; i < sizeof(need_dec) / sizeof(need_dec[0]); i++) {
        if (!avcodec_find_decoder(need_dec[i])) {
            printf("[ffmpeg-test] missing decoder %d\n", (int)need_dec[i]);
            return 0;
        }
    }
    if (!avcodec_find_encoder(AV_CODEC_ID_MP2) ||
        !avcodec_find_encoder(AV_CODEC_ID_MJPEG) ||
        !avcodec_find_encoder(AV_CODEC_ID_PCM_S16LE)) {
        return 0;
    }
    printf("[ffmpeg-test] codecs ok\n");

    int demuxers = 0, muxers = 0, protocols = 0;
    opaque = NULL;
    while (av_demuxer_iterate(&opaque)) {
        demuxers++;
    }
    opaque = NULL;
    while (av_muxer_iterate(&opaque)) {
        muxers++;
    }
    opaque = NULL;
    while (avio_enum_protocols(&opaque, 0)) {
        protocols++;
    }
    const char *demux_names[] = {"wav", "mp3", "mov", "matroska",
                                 "flac", "image2", "mpegts", "rtsp"};
    const char *mux_names[] = {"wav", "mp4", "matroska", "mp3",
                               "mpegts", "rtsp"};
    for (size_t i = 0; i < sizeof(demux_names) / sizeof(demux_names[0]); i++) {
        if (!av_find_input_format(demux_names[i])) {
            printf("[ffmpeg-test] missing demuxer %s\n", demux_names[i]);
            return 0;
        }
    }
    for (size_t i = 0; i < sizeof(mux_names) / sizeof(mux_names[0]); i++) {
        if (!av_guess_format(mux_names[i], NULL, NULL)) {
            printf("[ffmpeg-test] missing muxer %s\n", mux_names[i]);
            return 0;
        }
    }
    const char *protocol_names[] = {"file", "pipe", "http", "tcp",
                                    "udp", "rtmp", "rtp"};
    for (size_t i = 0; i < sizeof(protocol_names) / sizeof(protocol_names[0]);
         i++) {
        opaque = NULL;
        int found = 0;
        const char *name;
        while ((name = avio_enum_protocols(&opaque, 0)) != NULL) {
            if (strcmp(name, protocol_names[i]) == 0) {
                found = 1;
                break;
            }
        }
        if (!found) {
            printf("[ffmpeg-test] missing protocol %s\n", protocol_names[i]);
            return 0;
        }
    }
    if (demuxers < 250 || muxers < 100 || protocols < 20 ||
        avformat_network_init() < 0) {
        printf("[ffmpeg-test] tables %d %d %d\n", demuxers, muxers, protocols);
        return 0;
    }
    avformat_network_deinit();
    printf("[ffmpeg-test] formats ok\n");
    return 1;
}

static int test_decode_audio(int16_t *samples_out) {
    const char *path = "/tmp/ffmpeg-test.wav";
    if (!write_wav(path, samples_out)) {
        printf("[ffmpeg-test] wav write fail\n");
        return 0;
    }
    AVFormatContext *fmt = NULL;
    if (avformat_open_input(&fmt, path, NULL, NULL) < 0) {
        printf("[ffmpeg-test] open_input fail\n");
        return 0;
    }
    if (avformat_find_stream_info(fmt, NULL) < 0) {
        avformat_close_input(&fmt);
        printf("[ffmpeg-test] stream_info fail\n");
        return 0;
    }
    int audio = -1;
    for (unsigned int i = 0; i < fmt->nb_streams; i++) {
        if (fmt->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            audio = (int)i;
            break;
        }
    }
    if (audio < 0) {
        avformat_close_input(&fmt);
        return 0;
    }
    AVCodecParameters *par = fmt->streams[audio]->codecpar;
    const AVCodec *dec = avcodec_find_decoder(par->codec_id);
    AVCodecContext *cctx = dec ? avcodec_alloc_context3(dec) : NULL;
    if (!dec || !cctx || avcodec_parameters_to_context(cctx, par) < 0 ||
        avcodec_open2(cctx, dec, NULL) < 0) {
        avcodec_free_context(&cctx);
        avformat_close_input(&fmt);
        printf("[ffmpeg-test] decoder open fail\n");
        return 0;
    }
    AVPacket *pkt = av_packet_alloc();
    AVFrame *frame = av_frame_alloc();
    if (!pkt || !frame) {
        av_packet_free(&pkt);
        av_frame_free(&frame);
        avcodec_free_context(&cctx);
        avformat_close_input(&fmt);
        return 0;
    }
    int total = 0;
    int first_ok = 0, last_ok = 0;
    int failed = 0;
    while (av_read_frame(fmt, pkt) >= 0) {
        if (pkt->stream_index == audio) {
            if (avcodec_send_packet(cctx, pkt) < 0) {
                failed = 1;
            } else {
                for (;;) {
                    int rc = avcodec_receive_frame(cctx, frame);
                    if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF) {
                        break;
                    }
                    if (rc < 0 || frame->format != AV_SAMPLE_FMT_S16 ||
                        frame->nb_samples <= 0) {
                        failed = 1;
                        break;
                    }
                    int16_t *pcm = (int16_t *)frame->data[0];
                    if (total == 0) {
                        first_ok = pcm[0] == samples_out[0];
                    }
                    total += frame->nb_samples;
                    last_ok = pcm[frame->nb_samples - 1] ==
                              samples_out[WAV_SAMPLES - 1];
                    av_frame_unref(frame);
                }
            }
        }
        av_packet_unref(pkt);
        if (failed) {
            break;
        }
    }
    av_packet_free(&pkt);
    avcodec_send_packet(cctx, NULL);
    for (;;) {
        int rc = avcodec_receive_frame(cctx, frame);
        if (rc < 0) {
            break;
        }
        if (frame->format == AV_SAMPLE_FMT_S16 && frame->nb_samples > 0) {
            int16_t *pcm = (int16_t *)frame->data[0];
            if (total == 0) {
                first_ok = pcm[0] == samples_out[0];
            }
            total += frame->nb_samples;
            last_ok = pcm[frame->nb_samples - 1] ==
                      samples_out[WAV_SAMPLES - 1];
        }
        av_frame_unref(frame);
    }
    av_frame_free(&frame);
    avcodec_free_context(&cctx);
    avformat_close_input(&fmt);
    int ok = !failed && total == WAV_SAMPLES && first_ok && last_ok;
    if (!ok) {
        printf("[ffmpeg-test] decode detail failed=%d total=%d first=%d last=%d\n",
               failed, total, first_ok, last_ok);
    }
    return ok;
}

static int test_swresample(const int16_t *samples) {
    SwrContext *swr = swr_alloc_set_opts(
        NULL, AV_CH_LAYOUT_STEREO, AV_SAMPLE_FMT_S16, 16000,
        AV_CH_LAYOUT_MONO, AV_SAMPLE_FMT_S16, WAV_RATE, 0, NULL);
    if (!swr || swr_init(swr) < 0) {
        swr_free(&swr);
        return 0;
    }
    int out_cap = swr_get_out_samples(swr, WAV_SAMPLES);
    if (out_cap <= 0) {
        printf("[ffmpeg-test] swr out_cap %d\n", out_cap);
        swr_free(&swr);
        return 0;
    }
    int alloc_cap = out_cap + 64;
    uint8_t *out[1] = {NULL};
    if (av_samples_alloc(out, NULL, 2, alloc_cap, AV_SAMPLE_FMT_S16, 0) < 0) {
        swr_free(&swr);
        return 0;
    }
    const uint8_t *in[1] = {(const uint8_t *)samples};
    int rc = swr_convert(swr, out, alloc_cap, in, WAV_SAMPLES);
    int total = rc > 0 ? rc : 0;
    while (rc >= 0 && total < alloc_cap) {
        uint8_t *tail[1] = {out[0] + (size_t)total * 4};
        rc = swr_convert(swr, tail, alloc_cap - total, NULL, 0);
        if (rc <= 0) {
            break;
        }
        total += rc;
    }
    int ok = rc >= 0 && total >= WAV_SAMPLES * 2 - 16 &&
             total <= WAV_SAMPLES * 2 + 64;
    if (!ok) {
        printf("[ffmpeg-test] swr detail cap=%d total=%d rc=%d\n",
               out_cap, total, rc);
    }
    av_freep(&out[0]);
    swr_free(&swr);
    return ok;
}

static int test_swscale(void) {
    AVFrame *src = av_frame_alloc();
    AVFrame *dst = av_frame_alloc();
    if (!src || !dst) {
        av_frame_free(&src);
        av_frame_free(&dst);
        return 0;
    }
    src->format = AV_PIX_FMT_RGB24;
    src->width = 4;
    src->height = 4;
    dst->format = AV_PIX_FMT_YUV420P;
    dst->width = 4;
    dst->height = 4;
    if (av_frame_get_buffer(src, 0) < 0 ||
        av_frame_get_buffer(dst, 0) < 0) {
        av_frame_free(&src);
        av_frame_free(&dst);
        return 0;
    }
    for (int y = 0; y < src->height; y++) {
        unsigned char *row = src->data[0] + y * src->linesize[0];
        for (int x = 0; x < src->width; x++) {
            row[x * 3 + 0] = 255;
            row[x * 3 + 1] = 0;
            row[x * 3 + 2] = 0;
        }
    }
    struct SwsContext *sws = sws_getContext(
        src->width, src->height, AV_PIX_FMT_RGB24,
        dst->width, dst->height, AV_PIX_FMT_YUV420P,
        SWS_BILINEAR, NULL, NULL, NULL);
    int scaled = sws ? sws_scale(sws, (const uint8_t *const *)src->data,
                                 src->linesize, 0, src->height,
                                 dst->data, dst->linesize)
                     : -1;
    int ok = scaled == src->height && dst->data[0][0] > 0;
    sws_freeContext(sws);
    av_frame_free(&src);
    av_frame_free(&dst);
    return ok;
}

int main(void) {
    printf("[ffmpeg-test] start\n");
    const char *version = av_version_info();
    printf("[ffmpeg-test] version %s\n", version ? version : "?");
    if (!version || strncmp(version, "4.4.3", 5) != 0) {
        return 1;
    }
    if (!test_tables()) {
        return 1;
    }
    int16_t samples[WAV_SAMPLES];
    if (!test_decode_audio(samples)) {
        printf("[ffmpeg-test] decode fail\n");
        return 1;
    }
    printf("[ffmpeg-test] decode ok\n");
    if (!test_swresample(samples)) {
        printf("[ffmpeg-test] swresample fail\n");
        return 1;
    }
    printf("[ffmpeg-test] swresample ok\n");
    if (!test_swscale()) {
        printf("[ffmpeg-test] swscale fail\n");
        return 1;
    }
    printf("[ffmpeg-test] swscale ok\n");
    printf("[ffmpeg-test] ok\n");
    return 0;
}
