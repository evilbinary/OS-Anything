/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-31
 *
 * WebAssembly user-image loader.  Wasm cannot execute machine code from
 * linear memory, so each user program is statically linked into the same
 * wasm module and the OAFS2 image holds a tiny manifest ("WASMAPP:<name>").
 * loader_load resolves the manifest name to the app entry in the generated
 * table; all ELF loading code is replaced by this wasm-specific low layer.
 */

#include "loader.h"
#include "oa_wasm_apps.h"

static const char k_magic[] = "WASMAPP:";

static int starts_with_magic(const unsigned char *p, unsigned long size) {
    unsigned long n = sizeof(k_magic) - 1;
    if (size < n) {
        return 0;
    }
    for (unsigned long i = 0; i < n; i++) {
        if (p[i] != (unsigned char)k_magic[i]) {
            return 0;
        }
    }
    return 1;
}

static int name_equals(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void (*find_entry(const char *name))(int, char **, char **) {
    for (unsigned long i = 0; i < oa_wasm_apps_count; i++) {
        if (oa_wasm_apps[i].name && name_equals(oa_wasm_apps[i].name, name)) {
            return oa_wasm_apps[i].entry;
        }
    }
    return 0;
}

int loader_probe(const void *image, unsigned long size) {
    if (!image) {
        return 0;
    }
    return starts_with_magic((const unsigned char *)image, size);
}

int loader_load(const void *image, unsigned long size, oa_loaded_image_t *out) {
    if (!image || !out) {
        return -22;
    }
    const unsigned char *p = (const unsigned char *)image;
    if (!starts_with_magic(p, size)) {
        return -22;
    }
    unsigned long prefix = sizeof(k_magic) - 1;
    unsigned long i = prefix;
    char name[64];
    unsigned long n = 0;
    while (i < size && p[i] && p[i] != '\n' && p[i] != '\r' &&
           p[i] != ' ' && p[i] != '\t') {
        if (n + 1 < sizeof(name)) {
            name[n++] = (char)p[i];
        }
        i++;
    }
    name[n] = 0;
    void (*entry)(int, char **, char **) = find_entry(name);
    if (!entry) {
        return -22;
    }
    out->entry = (unsigned long)(unsigned long)(void *)entry;
    out->base = 0;
    out->size = 0;
    out->segments = 1;
    return 0;
}
