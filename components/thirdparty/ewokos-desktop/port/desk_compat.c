/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Compatibility shims for the ewokos-desktop port.  Host builds use stdio;
 * OS-Anything EL0 builds use libuser oa_open/oa_read/oa_lseek/oa_close so the
 * upstream libdui theme JSON scanner works unchanged on both sides.
 */

#include "desk_compat.h"

#include <stdlib.h>

#if defined(__APPLE__) || defined(__linux__)
#include <stdio.h>
#else
#include "libuser.h"
#endif

char *desk_read_text_file(const char *path, int *len) {
    if (len) {
        *len = 0;
    }
    if (!path || !path[0]) {
        return NULL;
    }
#if defined(__APPLE__) || defined(__linux__)
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    long sz = ftell(f);
    if (sz < 0 || sz > 1024L * 1024L) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    char *txt = (char *)malloc((size_t)sz + 1);
    if (!txt) {
        fclose(f);
        return NULL;
    }
    size_t rd = fread(txt, 1, (size_t)sz, f);
    fclose(f);
    txt[rd] = 0;
    if (len) {
        *len = (int)rd;
    }
    return txt;
#else
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        return NULL;
    }
    long sz = oa_lseek(fd, 0, 2);
    if (sz < 0 || sz > 1024L * 1024L) {
        (void)oa_close(fd);
        return NULL;
    }
    if (oa_lseek(fd, 0, 0) < 0) {
        (void)oa_close(fd);
        return NULL;
    }
    char *txt = (char *)malloc((size_t)sz + 1);
    if (!txt) {
        (void)oa_close(fd);
        return NULL;
    }
    unsigned long done = 0;
    while (done < (unsigned long)sz) {
        long n = oa_read(fd, txt + done, (unsigned long)sz - done);
        if (n <= 0) {
            break;
        }
        done += (unsigned long)n;
    }
    (void)oa_close(fd);
    txt[done] = 0;
    if (len) {
        *len = (int)done;
    }
    return txt;
#endif
}

const char *desk_getenv(const char *name) {
#if defined(__APPLE__) || defined(__linux__)
    return name ? getenv(name) : NULL;
#else
    (void)name;
    return NULL;
#endif
}
