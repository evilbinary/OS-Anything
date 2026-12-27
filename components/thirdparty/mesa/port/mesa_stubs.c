/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-27
 *
 * Link-time stubs for freedreno generations/tools that we do not compile.
 */

#include <stdint.h>
#include <string.h>

struct pipe_screen;
struct nir_shader_compiler_options;
struct build_id_note {
    uint8_t dummy;
};

static const unsigned char g_build_id[20] = {0};
static const struct build_id_note g_build_note;

void fd2_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

void fd3_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

void fd4_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

void fd5_screen_init(struct pipe_screen *pscreen) {
    (void)pscreen;
}

const struct nir_shader_compiler_options *ir2_get_compiler_options(void) {
    return 0;
}

const struct build_id_note *build_id_find_nhdr_for_addr(const void *addr) {
    (void)addr;
    return &g_build_note;
}

unsigned build_id_length(const struct build_id_note *note) {
    (void)note;
    return sizeof(g_build_id);
}

const uint8_t *build_id_data(const struct build_id_note *note) {
    (void)note;
    return g_build_id;
}

void copy_build_id_to_sha1(uint8_t sha1[32],
                           const struct build_id_note *note) {
    (void)note;
    memset(sha1, 0, 32);
}
