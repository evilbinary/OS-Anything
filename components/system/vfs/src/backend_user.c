/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vfs_internal.h"

int vfs_backend_store_init(void) {
    return 0;
}

long vfs_backend_store_load(void *buf, unsigned long len) {
    (void)buf;
    (void)len;
    return 0;
}

int vfs_backend_store_save(const void *buf, unsigned long len) {
    (void)buf;
    (void)len;
    return 0;
}

int vfs_backend_mount_all(void) {
    return 0;
}

void vfs_page_retain(unsigned long pa) {
    (void)pa;
}

void vfs_page_release(unsigned long pa) {
    (void)pa;
}

int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}
