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
#define YLLM_TEST_TOKENS 8

static int on_token(uint32_t id, void *ctx) {
    (void)ctx;
    printf("[yllm-test] token id=%u\n", (unsigned int)id);
    fflush(stdout);
    return 0;
}

int main(void) {
    printf("[yllm-test] start\n");
    ylog_open(NULL);

    char err[512];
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

    Vocab vocab;
    memset(&vocab, 0, sizeof(vocab));
    if (vocab_load(YLLM_TEST_VOCAB, &vocab) != 0) {
        printf("[yllm-test] vocab load failed\n");
        return 1;
    }

    Engine engine;
    memset(&engine, 0, sizeof(engine));
    if (engine_init(&engine, YLLM_TEST_MODEL, 0, 2, err, sizeof(err)) != 0) {
        printf("[yllm-test] engine init failed: %s\n", err);
        vocab_free(&vocab);
        return 1;
    }
    printf("[yllm-test] engine ready vocab=%d hidden=%u layers=%u\n",
           vocab.n, (unsigned int)engine.ws.model.h.hidden,
           (unsigned int)engine.ws.model.h.n_blocks);

    uint32_t ids[64];
    memset(ids, 0, sizeof(ids));
    const char *prompt = "Hello";
    int nprompt = vocab_encode(&vocab, prompt, ids, (int)(sizeof(ids) / sizeof(ids[0])));
    printf("[yllm-test] prompt tokens: %d\n", nprompt);
    if (nprompt <= 0) {
        engine_free(&engine);
        vocab_free(&vocab);
        return 1;
    }

    EngineTimings tim;
    memset(&tim, 0, sizeof(tim));
    int rc = engine_generate(&engine, ids, nprompt, YLLM_TEST_TOKENS,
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

    engine_free(&engine);
    vocab_free(&vocab);
    unlink(YLLM_TEST_MODEL);
    unlink(YLLM_TEST_VOCAB);
    printf("[yllm-test] done\n");
    return rc == 0 ? 0 : 1;
}
