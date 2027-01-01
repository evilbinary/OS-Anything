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
#include <string.h>

#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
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
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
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
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    return name ? getenv(name) : NULL;
#else
    (void)name;
    return NULL;
#endif
}

int desk_write_text_file(const char *path, const char *text, unsigned long len) {
    if (!path || !path[0] || (!text && len != 0)) {
        return -22;
    }
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    FILE *f = fopen(path, "wb");
    if (!f) {
        return -5;
    }
    size_t wr = len ? fwrite(text, 1, (size_t)len, f) : 0;
    fclose(f);
    return wr == (size_t)len ? 0 : -5;
#else
    int fd = (int)oa_open(path, OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd < 0) {
        return -5;
    }
    unsigned long done = 0;
    while (done < len) {
        long n = oa_write(fd, text + done, len - done);
        if (n <= 0) {
            (void)oa_close(fd);
            return -5;
        }
        done += (unsigned long)n;
    }
    (void)oa_close(fd);
    return 0;
#endif
}

int desk_list_dir(const char *path, desk_dirent_t *out, int max) {
    if (!path || !out || max <= 0) {
        return -22;
    }
    int count = 0;
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    DIR *dir = opendir(path);
    if (!dir) {
        return -2;
    }
    struct dirent *de;
    while ((de = readdir(dir)) != NULL && count < max) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) {
            continue;
        }
        desk_dirent_t *slot = &out[count];
        memset(slot, 0, sizeof(*slot));
        size_t n = strlen(de->d_name);
        if (n >= sizeof(slot->name)) {
            n = sizeof(slot->name) - 1;
        }
        memcpy(slot->name, de->d_name, n);
        slot->name[n] = 0;
        char full[256];
        if (snprintf(full, sizeof(full), "%s/%s", path, de->d_name) > 0) {
            struct stat st;
            if (stat(full, &st) == 0) {
                slot->type = S_ISDIR(st.st_mode) ? 2 : 1;
                slot->size = (unsigned long)st.st_size;
            }
        }
        if (slot->type == 0) {
#if defined(_WIN32)
            slot->type = 1;
#else
            slot->type = de->d_type == DT_DIR ? 2 : 1;
#endif
        }
        count++;
    }
    closedir(dir);
    return count;
#else
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd < 0) {
        return -2;
    }
    for (;;) {
        oa_dirent_t de;
        memset(&de, 0, sizeof(de));
        long rc = oa_getdents(fd, &de);
        if (rc <= 0) {
            break;
        }
        if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0) {
            continue;
        }
        if (count >= max) {
            break;
        }
        desk_dirent_t *slot = &out[count];
        memset(slot, 0, sizeof(*slot));
        slot->type = de.type;
        size_t n = strlen(de.name);
        if (n >= sizeof(slot->name)) {
            n = sizeof(slot->name) - 1;
        }
        memcpy(slot->name, de.name, n);
        slot->name[n] = 0;
        count++;
    }
    (void)oa_close(fd);
    return count;
#endif
}

long desk_ps(char *buf, unsigned long len) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    if (!buf || len == 0) {
        return -22;
    }
    const char *fake =
        "PID PPID NAME STATE CPU LEVEL MEM EXIT CPU%\n"
        "1 0 init runnable 0 kernel 64K 0 0%\n"
        "2 0 shell runnable 0 user 512K 0 1%\n"
        "3 0 vfs blocked 0 user 256K 0 2%\n"
        "4 0 xserver blocked 0 user 4M 0 8%\n"
        "5 0 ewokos-desktop runnable 0 user 8M 0 12%\n";
    unsigned long n = (unsigned long)strlen(fake);
    if (n >= len) {
        n = len - 1;
    }
    memcpy(buf, fake, n);
    buf[n] = 0;
    return (long)n;
#else
    return oa_ps(buf, len);
#endif
}

long desk_clock_ms(void) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    static long fake;
    fake += 16;
    return fake;
#else
    return oa_clock_ms();
#endif
}

long desk_kill(long pid) {
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
    (void)pid;
    return -95;
#else
    return oa_kill(pid, 15);
#endif
}
