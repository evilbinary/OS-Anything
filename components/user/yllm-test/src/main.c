/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 */

#include "yllm.h"
#include "convert.h"
#include "log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define YLLM_TEST_MODEL "/tmp/yllm-dummy.llf"
#define YLLM_TEST_VOCAB "/tmp/yllm-vocab.txt"
#define YLLM_TEST_REAL_MODEL "/mnt/model.llf"
#define YLLM_TEST_REAL_VOCAB "/mnt/vocab.txt"
#define YLLM_TEST_TOKENS 8
#define YLLM_TEST_REAL_TOKENS 10

static uint32_t g_out_ids[32];
static int g_out_n;
static int g_stop_after_token;

static int on_token(uint32_t id, void *ctx) {
    (void)ctx;
    printf("[yllm-test] token id=%u\n", (unsigned int)id);
    fflush(stdout);
    if (g_out_n < (int)(sizeof(g_out_ids) / sizeof(g_out_ids[0]))) {
        g_out_ids[g_out_n++] = id;
    }
    return g_stop_after_token;
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return 0;
    }
    fclose(f);
    return 1;
}

int main(void) {
    printf("[yllm-test] start\n");
    ylog_open(NULL);

    char err[512];
    int real = file_exists(YLLM_TEST_REAL_MODEL) &&
               file_exists(YLLM_TEST_REAL_VOCAB);
    const char *model_path = real ? YLLM_TEST_REAL_MODEL : YLLM_TEST_MODEL;
    const char *vocab_path = real ? YLLM_TEST_REAL_VOCAB : YLLM_TEST_VOCAB;

    if (real) {
        printf("[yllm-test] model %s\n", model_path);
    } else {
        unlink(YLLM_TEST_MODEL);
        unlink(YLLM_TEST_VOCAB);

        /* Small dummy model: blocks=1, hidden=32, heads=4, kv_heads=2,
         * vocab=128, seq=64.  Keeps the LLF file well inside the VFS ramfs
         * volatile-file limit and makes a decode step finish in QEMU quickly. */
        if (convert_dummy(YLLM_TEST_MODEL, 1, 32, 4, 2, 128, 64, 42,
                          err, sizeof(err)) != 0) {
            printf("[yllm-test] dummy model failed: %s\n", err);
            return 1;
        }
        if (dummy_vocab(YLLM_TEST_VOCAB, 128, err, sizeof(err)) != 0) {
            printf("[yllm-test] vocab failed: %s\n", err);
            return 1;
        }
        printf("[yllm-test] dummy model ok\n");
    }

    Vocab vocab;
    memset(&vocab, 0, sizeof(vocab));
    if (vocab_load(vocab_path, &vocab) != 0) {
        printf("[yllm-test] vocab load failed\n");
        return 1;
    }
    if (real) {
        printf("[yllm-test] vocab ok %d\n", vocab.n);
    }

    Engine engine;
    memset(&engine, 0, sizeof(engine));
    if (engine_init(&engine, model_path, 0, 2, err, sizeof(err)) != 0) {
        printf("[yllm-test] engine init failed: %s\n", err);
        vocab_free(&vocab);
        return 1;
    }
    printf("[yllm-test] engine ready vocab=%d hidden=%u layers=%u\n",
           vocab.n, (unsigned int)engine.ws.model.h.hidden,
           (unsigned int)engine.ws.model.h.n_blocks);
    if (real) {
        engine_set_kv_q8(&engine);
    }

    uint32_t ids[64];
    memset(ids, 0, sizeof(ids));
    const char *prompt = real ? "Once upon a time" : "Hello";
    int nprompt = vocab_encode(&vocab, prompt, ids, (int)(sizeof(ids) / sizeof(ids[0])));
    printf("[yllm-test] prompt tokens: %d\n", nprompt);
    if (nprompt <= 0) {
        engine_free(&engine);
        vocab_free(&vocab);
        return 1;
    }

    EngineTimings tim;
    memset(&tim, 0, sizeof(tim));
    g_out_n = 0;
    g_stop_after_token = 0;
    int ntokens = real ? YLLM_TEST_REAL_TOKENS : YLLM_TEST_TOKENS;
    int rc = engine_generate(&engine, ids, nprompt, ntokens,
                             0.0f, 1.0f, 42, -1, on_token, NULL, &tim,
                             err, sizeof(err));
    printf("[yllm-test] prefill: %u tokens %llu ms\n",
           (unsigned int)tim.n_prefill,
           (unsigned long long)tim.prefill_ms);
    printf("[yllm-test] decode: %u tokens %llu ms\n",
           (unsigned int)tim.n_decode,
           (unsigned long long)tim.decode_ms);
    if (rc != 0) {
        printf("[yllm-test] generate failed: %s\n", err);
    } else {
        printf("[yllm-test] generate ok\n");
    }
    if (g_out_n > 0) {
        char text[256];
        int tn = vocab_decode(&vocab, g_out_ids, g_out_n, text, sizeof(text));
        if (tn >= 0) {
            text[tn < (int)sizeof(text) ? tn : (int)sizeof(text) - 1] = 0;
            for (int i = 0; text[i]; i++) {
                if ((unsigned char)text[i] < 0x20 || (unsigned char)text[i] == 0x7f) {
                    text[i] = ' ';
                }
            }
            printf("[yllm-test] text=\"%s\"\n", text);
        }
    }

    engine_free(&engine);
    vocab_free(&vocab);
    if (!real) {
        unlink(YLLM_TEST_MODEL);
        unlink(YLLM_TEST_VOCAB);
    }
    printf("[yllm-test] done\n");
    return rc == 0 ? 0 : 1;
}
