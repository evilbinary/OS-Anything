/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-30
 *
 * EL0 media player for the audio.v1 service.  It streams PCM/WAV files
 * (48 kHz, stereo, S16_LE) on top of the audio_* client API and, when no
 * file argument is supplied, plays a built-in 440 Hz test tone.
 */

#include "audio.h"
#include "fs.h"
#include "libuser.h"
#include "runtime.h"

#include <string.h>

#define PLAYER_CHUNK AUDIO_PERIOD_BYTES
#define PLAYER_READY_TIMEOUT_MS 180000u
#define PLAYER_DRAIN_TIMEOUT_MS 60000u
#define PLAYER_TONE_PERIODS 70u

static uint8_t g_pcm[PLAYER_CHUNK];
static unsigned int g_phase;

static void player_log(const char *text) {
    if (text && text[0]) {
        (void)rt_console_write_async(text, strlen(text));
    }
}

static uint32_t le16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static int tag_eq(const uint8_t *p, const char *tag) {
    return p[0] == (uint8_t)tag[0] && p[1] == (uint8_t)tag[1] &&
           p[2] == (uint8_t)tag[2] && p[3] == (uint8_t)tag[3];
}

static void fill_tone(void) {
    const unsigned frames = PLAYER_CHUNK / 4u;
    const unsigned step = (unsigned)((440ULL * 0x100000000ULL) / 48000ULL);
    int16_t *pcm = (int16_t *)g_pcm;
    for (unsigned i = 0; i < frames; i++) {
        g_phase += step;
        uint32_t pos = g_phase >> 16;
        int32_t sample = (int32_t)(pos & 0x7fffu) - 0x4000;
        if (pos & 0x8000u) {
            sample = -sample;
        }
        sample = sample >> 1;
        pcm[2 * i] = (int16_t)sample;
        pcm[2 * i + 1] = (int16_t)sample;
    }
}

static int wait_ready(void) {
    long start = rt_monotonic_ms();
    for (;;) {
        int rc = audio_poll();
        if (rc == 0) {
            return 0;
        }
        if (rc < 0) {
            return rc;
        }
        long now = rt_monotonic_ms();
        if (start > 0 && now > 0 && now - start > (long)PLAYER_READY_TIMEOUT_MS) {
            return -1;
        }
        rt_sleep_ticks(1);
    }
}

static int write_all_pcm(const uint8_t *data, unsigned int bytes) {
    long start = rt_monotonic_ms();
    unsigned int sent = 0;
    while (sent < bytes) {
        int prc = audio_poll();
        if (prc < 0) {
            return prc;
        }
        int wrote = audio_write(data + sent, bytes - sent);
        if (wrote < 0) {
            return wrote;
        }
        if (wrote > 0) {
            sent += (unsigned int)wrote;
            continue;
        }
        long now = rt_monotonic_ms();
        if (start > 0 && now > 0 && now - start > (long)PLAYER_DRAIN_TIMEOUT_MS) {
            return -1;
        }
        rt_sleep_ticks(1);
    }
    return (int)sent;
}

static int wait_drained(void) {
    long start = rt_monotonic_ms();
    for (;;) {
        int prc = audio_poll();
        if (prc < 0) {
            return prc;
        }
        int drc = audio_drain();
        if (drc == 1) {
            return 0;
        }
        if (drc == 3) {
            return -1;
        }
        long now = rt_monotonic_ms();
        if (start > 0 && now > 0 && now - start > (long)PLAYER_DRAIN_TIMEOUT_MS) {
            return -1;
        }
        rt_sleep_ticks(1);
    }
}

static int play_tone(void) {
    player_log("[mp3-player] sink ready, playing test tone\n");
    for (unsigned period = 0; period < PLAYER_TONE_PERIODS; period++) {
        fill_tone();
        if (write_all_pcm(g_pcm, PLAYER_CHUNK) < 0) {
            return -1;
        }
    }
    return wait_drained();
}

typedef struct {
    long fd;
    unsigned long data_offset;
    unsigned long data_bytes;
    int is_raw;
} pcm_file_t;

static int pcm_open(const char *path, pcm_file_t *out) {
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        return (int)fd;
    }
    uint8_t hdr[512];
    long got = fs_read(fd, hdr, sizeof(hdr));
    if (got <= 0) {
        fs_close(fd);
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->fd = fd;
    if (((unsigned long)got >= 3 && hdr[0] == 'I' && hdr[1] == 'D' &&
         hdr[2] == '3') ||
        (got >= 2 && hdr[0] == 0xffu && (hdr[1] & 0xe0u) == 0xe0u)) {
        fs_close(fd);
        return -3;
    }
    if ((unsigned long)got >= 12 && tag_eq(hdr, "RIFF") &&
        tag_eq(hdr + 8, "WAVE")) {
        unsigned long pos = 12;
        int have_fmt = 0;
        int fmt_ok = 0;
        unsigned long data_off = 0;
        unsigned long data_size = 0;
        while (pos + 8 <= (unsigned long)got) {
            const uint8_t *chunk = hdr + pos;
            unsigned long size = le32(chunk + 4);
            unsigned long payload = pos + 8;
            if (tag_eq(chunk, "fmt ")) {
                if (payload + 16 <= (unsigned long)got) {
                    const uint8_t *fmt = hdr + payload;
                    unsigned format = le16(fmt);
                    unsigned channels = le16(fmt + 2);
                    unsigned rate = le32(fmt + 4);
                    unsigned bits = le16(fmt + 14);
                    have_fmt = 1;
                    fmt_ok = (format == 1u && channels == 2u &&
                              rate == 48000u && bits == 16u);
                }
            } else if (tag_eq(chunk, "data")) {
                data_off = payload;
                data_size = size;
                break;
            }
            unsigned long next = payload + size + (size & 1u);
            if (next <= pos || next > (unsigned long)got) {
                break;
            }
            pos = next;
        }
        if (!have_fmt || !fmt_ok || data_off == 0) {
            fs_close(fd);
            return -2;
        }
        if (fs_lseek(fd, (long)data_off, FS_SEEK_SET) < 0) {
            fs_close(fd);
            return -1;
        }
        out->data_offset = data_off;
        out->data_bytes = data_size;
        out->is_raw = 0;
        return 0;
    }
    /* Not RIFF/WAVE: treat as headerless 48 kHz stereo S16_LE PCM. */
    if (fs_lseek(fd, 0, FS_SEEK_SET) < 0) {
        fs_close(fd);
        return -1;
    }
    out->is_raw = 1;
    return 0;
}

static int read_full(pcm_file_t *file, uint8_t *buf, unsigned long want,
                     unsigned long *have) {
    unsigned long total = 0;
    while (total < want) {
        if (!file->is_raw && file->data_bytes > 0 &&
            total >= file->data_bytes) {
            break;
        }
        unsigned long chunk = want - total;
        if (!file->is_raw && file->data_bytes > 0) {
            unsigned long left = file->data_bytes - total;
            if (chunk > left) {
                chunk = left;
            }
        }
        long n = fs_read(file->fd, buf + total, chunk);
        if (n < 0) {
            return (int)n;
        }
        if (n == 0) {
            break;
        }
        total += (unsigned long)n;
    }
    *have = total;
    return 0;
}

static int play_file(const char *path) {
    pcm_file_t file;
    int rc = pcm_open(path, &file);
    if (rc == -3) {
        player_log("[mp3-player] MP3 frames need a decoder; provide WAV/PCM\n");
        return -1;
    }
    if (rc == -2) {
        player_log("[mp3-player] unsupported WAV (need 48 kHz stereo S16_LE)\n");
        return -1;
    }
    if (rc < 0) {
        player_log("[mp3-player] open failed\n");
        return -1;
    }
    char line[160];
    oa_snprintf(line, sizeof(line), "[mp3-player] playing %s\n", path);
    player_log(line);
    for (;;) {
        unsigned long have = 0;
        rc = read_full(&file, g_pcm, PLAYER_CHUNK, &have);
        if (rc < 0) {
            fs_close(file.fd);
            return rc;
        }
        if (have == 0) {
            break;
        }
        unsigned int bytes = (unsigned int)(have & ~3UL);
        if (bytes == 0) {
            break;
        }
        int wr = write_all_pcm(g_pcm, bytes);
        if (wr < 0) {
            fs_close(file.fd);
            return wr;
        }
        if (have < PLAYER_CHUNK) {
            break;
        }
    }
    fs_close(file.fd);
    return wait_drained();
}

int main(int argc, char **argv) {
    char line[256];
    audio_status_t st;
    memset(&st, 0, sizeof(st));
    const char *path = argc > 1 ? argv[1] : 0;
    int ok = 1;

    if (audio_init() != 0) {
        player_log("[mp3-player] audio init failed\n");
        return 1;
    }
    (void)audio_set_volume(60);
    if (wait_ready() != 0) {
        player_log("[mp3-player] audio sink not ready\n");
        ok = 0;
    } else if (path && strcmp(path, "tone") != 0) {
        if (play_file(path) != 0) {
            ok = 0;
        }
    } else {
        if (play_tone() != 0) {
            ok = 0;
        }
    }
    (void)audio_get_status(&st);
    if (ok) {
        if (audio_stop() != 0) {
            ok = 0;
        } else {
            for (int i = 0; i < 50; i++) {
                (void)audio_poll();
                rt_sleep_ticks(1);
            }
        }
    }
    (void)audio_get_status(&st);
    if (st.failed) {
        ok = 0;
    }
    oa_snprintf(line, sizeof(line),
                "[mp3-player] %s ready=%u stage=%u/%s submitted=%u "
                "completed=%u error=%d\n",
                ok ? "ok" : "failed", st.ready, st.stage, st.stage_name,
                st.submitted, st.completed, st.error);
    player_log(line);
    return ok ? 0 : 1;
}
