/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP (MateBook E Go / gaokun3) ADSP AudioReach + SoundWire + WSA8835
 * speaker playback driver (audio.v1).
 */

#include "snd_internal.h"
#include "audio_ops.h"

#include <string.h>

enum {
    ST_IDLE = 0,
    ST_ADSP,
    ST_PLAYBACK,
    ST_READY,
    ST_FAILED,
};

static unsigned g_stage = ST_IDLE;
static unsigned g_started;
static char g_stage_name[40] = "idle";
static char g_last_error[48];

void snd_set_stage(unsigned stage, const char *name) {
    g_stage = stage;
    if (name) {
        strncpy(g_stage_name, name, sizeof(g_stage_name) - 1);
        g_stage_name[sizeof(g_stage_name) - 1] = 0;
    }
}

void snd_set_error(const char *text) {
    if (text) {
        strncpy(g_last_error, text, sizeof(g_last_error) - 1);
        g_last_error[sizeof(g_last_error) - 1] = 0;
    }
}

static void gpr_receive(void *context, const uint8_t *data, uint32_t bytes) {
    (void)context;
    snd_lpass_receive(data, bytes);
    snd_graph_receive(data, bytes);
    snd_pcm_receive(data, bytes);
    snd_playback_receive(data, bytes);
}

static int audio_init_impl(void) {
    if (g_started) {
        return 0;
    }
    memset(g_last_error, 0, sizeof(g_last_error));
    g_stage = ST_ADSP;
    snd_set_stage(ST_ADSP, "adsp");
    snd_adsp_register_receive(gpr_receive, 0);
    snd_log("[snd] audio driver start\n");
    g_started = 1;
    return 0;
}

static int audio_poll_impl(void) {
    if (!g_started) {
        return -1;
    }
    if (g_stage == ST_FAILED) {
        return -1;
    }
    if (g_stage == ST_ADSP) {
        snd_adsp_poll();
        if (snd_adsp_failed()) {
            g_stage = ST_FAILED;
            snd_set_stage(ST_FAILED, "failed-adsp");
            snd_set_error("ADSP bring-up failed");
            return -1;
        }
        if (!snd_adsp_ready()) {
            return 1;
        }
        snd_log("[snd] ADSP ready, starting playback bring-up\n");
        snd_set_stage(ST_PLAYBACK, "lpass");
        if (snd_playback_begin() != 0) {
            g_stage = ST_FAILED;
            snd_set_stage(ST_FAILED, "failed-playback");
            snd_set_error("playback init failed");
            return -1;
        }
    }
    if (g_stage == ST_PLAYBACK || g_stage == ST_READY) {
        snd_adsp_poll();
        if (snd_adsp_failed()) {
            g_stage = ST_FAILED;
            snd_set_stage(ST_FAILED, "failed-adsp");
            snd_set_error("ADSP transport failed");
            return -1;
        }
        if (snd_playback_poll() < 0) {
            g_stage = ST_FAILED;
            snd_set_stage(ST_FAILED, "failed-playback");
            snd_set_error("PCM playback failed");
            return -1;
        }
        audio_status_t st;
        memset(&st, 0, sizeof(st));
        snd_playback_get_summary(&st);
        if (st.failed) {
            g_stage = ST_FAILED;
            snd_set_stage(ST_FAILED, "failed-playback");
            snd_set_error("PCM pipeline fault");
            return -1;
        }
        if (st.ready) {
            if (g_stage != ST_READY) {
                snd_set_stage(ST_READY, "active");
            }
            g_stage = ST_READY;
            return 0;
        }
        return 1;
    }
    return 0;
}

static int audio_write_impl(const void *pcm, unsigned int bytes) {
    if (!g_started) {
        return 0;
    }
    if (g_stage == ST_FAILED) {
        return 0;
    }
    return snd_playback_write(pcm, bytes);
}

static int audio_set_volume_impl(unsigned int percent) {
    if (!g_started || g_stage == ST_FAILED) {
        return -1;
    }
    return snd_playback_volume(percent);
}

static int audio_drain_impl(void) {
    if (!g_started) {
        return 3;
    }
    return snd_playback_drain();
}

static int audio_stop_impl(void) {
    if (!g_started) {
        return 0;
    }
    if (g_stage == ST_FAILED) {
        return -1;
    }
    return snd_playback_stop();
}

static int audio_get_status_impl(audio_status_t *out) {
    if (!out) {
        return -22;
    }
    memset(out, 0, sizeof(*out));
    out->sample_rate = SND_PCM_RATE;
    out->channels = 2;
    out->bits = 16;
    out->period_bytes = SND_PERIOD_BYTES;
    out->buffer_bytes = SND_BUFFER_BYTES;
    out->volume = SND_VOLUME_DEFAULT;
    if (g_started) {
        snd_playback_get_summary(out);
    }
    out->stage = g_stage;
    out->failed = g_stage == ST_FAILED ? 1u : out->failed;
    out->ready = g_stage == ST_READY ? 1u : 0u;
    strncpy(out->stage_name, g_stage_name, sizeof(out->stage_name) - 1);
    strncpy(out->last_error, g_last_error, sizeof(out->last_error) - 1);
    return 0;
}

const oa_audio_ops_t snd_sc8280xp_ops = {
    .init = audio_init_impl,
    .poll = audio_poll_impl,
    .write = audio_write_impl,
    .set_volume = audio_set_volume_impl,
    .drain = audio_drain_impl,
    .stop = audio_stop_impl,
    .get_status = audio_get_status_impl,
};

#ifndef OA_AUDIO_OPS_ONLY
int audio_init(void) { return audio_init_impl(); }
int audio_poll(void) { return audio_poll_impl(); }
int audio_write(const void *pcm, unsigned int bytes) {
    return audio_write_impl(pcm, bytes);
}
int audio_set_volume(unsigned int percent) {
    return audio_set_volume_impl(percent);
}
int audio_drain(void) { return audio_drain_impl(); }
int audio_stop(void) { return audio_stop_impl(); }
int audio_get_status(audio_status_t *out) { return audio_get_status_impl(out); }
#endif /* OA_AUDIO_OPS_ONLY */
