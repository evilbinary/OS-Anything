/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * SC8280XP speaker smoke test: brings up the audio driver, streams one second
 * of 440 Hz stereo 48 kHz S16_LE PCM and records the result in
 * /fat/SOUND_TEST.TXT.
 */

#include "audio.h"
#include "fs.h"
#include "libuser.h"
#include "mk.h"

#include <string.h>

#define TEST_PERIODS 24u
#define TEST_TIMEOUT_MS 180000u
#define PI 3.14159265358979323846

static int16_t g_pcm[AUDIO_PERIOD_BYTES / 2u];
static unsigned g_phase;

static void test_log(const char *text) {
    if (text && text[0]) {
        (void)mk_console_write_async(text, strlen(text));
    }
}

static uint64_t test_now_ms(void) {
    uint64_t value, freq;
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(value));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    return freq ? (value * 1000ULL) / freq : 0;
}

static void fill_tone(unsigned period) {
    const unsigned frames = AUDIO_PERIOD_BYTES / 4u;
    const unsigned step = (unsigned)((440ULL * 0x100000000ULL) / 48000ULL);
    (void)period;
    for (unsigned i = 0; i < frames; i++) {
        g_phase += step;
        /* Simple triangle wave; amplitude 25% avoids clipping at max volume. */
        uint32_t pos = g_phase >> 16;
        int32_t sample = (int32_t)(pos & 0x7fffu) - 0x4000;
        if (pos & 0x8000u) {
            sample = -sample;
        }
        sample = sample >> 1;
        g_pcm[2 * i] = (int16_t)sample;
        g_pcm[2 * i + 1] = (int16_t)sample;
    }
}

static void write_result(const char *line) {
    long fd = fs_open("/fat/SOUND_TEST.TXT",
                      FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd >= 0) {
        (void)fs_write(fd, line, strlen(line));
        (void)fs_write(fd, "\n", 1);
        (void)fs_close(fd);
    }
}

int main(void) {
    char line[256];
    unsigned sent = 0;
    unsigned polls = 0;
    uint64_t start = test_now_ms();
    int ok = 1;
    audio_status_t st;
    memset(&st, 0, sizeof(st));

    (void)audio_init();
    (void)audio_set_volume(60);
    test_log("[sound-test] starting\n");
    for (;;) {
        int rc = audio_poll();
        polls++;
        if (rc == 0) {
            break;
        }
        if (rc < 0) {
            ok = 0;
            break;
        }
        if (test_now_ms() - start > TEST_TIMEOUT_MS) {
            ok = 0;
            break;
        }
        mk_sleep_ticks(1);
    }
    if (ok) {
        test_log("[sound-test] PCM ready, streaming tone\n");
        uint64_t play_start = test_now_ms();
        int next_period = 0;
        while (sent < TEST_PERIODS ||
               audio_drain() != 1) {
            int prc = audio_poll();
            if (prc < 0) {
                ok = 0;
                break;
            }
            while (sent < TEST_PERIODS) {
                fill_tone((unsigned)next_period);
                int wrote = audio_write(g_pcm, sizeof(g_pcm));
                if (wrote <= 0) {
                    break;
                }
                sent++;
                next_period++;
            }
            if (sent >= TEST_PERIODS && audio_drain() == 1) {
                break;
            }
            if (test_now_ms() - play_start > TEST_TIMEOUT_MS) {
                ok = 0;
                break;
            }
            mk_sleep_ticks(1);
        }
        if (ok) {
            mk_sleep_ticks(80);
            for (int i = 0; i < 20; i++) {
                (void)audio_poll();
                mk_sleep_ticks(1);
            }
        }
    }
    (void)audio_get_status(&st);
    if (ok) {
        if (audio_stop() != 0) {
            ok = 0;
        } else {
            for (int i = 0; i < 50; i++) {
                (void)audio_poll();
                mk_sleep_ticks(1);
            }
        }
    }
    (void)audio_get_status(&st);
    if (st.failed || st.completed < TEST_PERIODS) {
        ok = 0;
    }
    oa_snprintf(line, sizeof(line),
                "[sound-test] %s ready=%u failed=%u stage=%u/%s "
                "sent=%u submitted=%u completed=%u queued=%u polls=%u "
                "error=%d", ok ? "ok" : "failed", st.ready, st.failed,
                st.stage, st.stage_name, sent, st.submitted, st.completed,
                st.queued, polls, st.error);
    test_log(line);
    test_log("\n");
    write_result(line);
    return ok ? 0 : 1;
}
