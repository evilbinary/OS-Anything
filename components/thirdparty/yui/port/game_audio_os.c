/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * No-op audio backend for the YUI game module on OS-Anything.  The upstream
 * game/audio.c pulls in miniaudio's device backend, which has no OS-Anything
 * audio service; keep every game_audio_* symbol linkable while disabling
 * playback.
 */

#include "game.h"

#if YUI_WITH_GAME

void game_audio_init(void) {
}

void game_audio_shutdown(void) {
}

int game_audio_play_sfx(const char *path) {
    (void)path;
    return 0;
}

int game_audio_play_bgm(const char *path, int loop) {
    (void)path;
    (void)loop;
    return 0;
}

void game_audio_stop_bgm(void) {
}

void game_audio_set_volume(float volume) {
    (void)volume;
}

#endif /* YUI_WITH_GAME */
