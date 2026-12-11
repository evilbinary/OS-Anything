/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#ifndef OA_OAFS2_H
#define OA_OAFS2_H

#define OA_OAFS2_TYPE_FILE 1
#define OA_OAFS2_TYPE_DIR 2
#define OA_OAFS2_NAME_MAX 47

typedef struct {
    int type;
    unsigned int size;
} oa_oafs2_stat_t;

typedef struct {
    int type;
    char name[OA_OAFS2_NAME_MAX + 1];
} oa_oafs2_dirent_t;

int oafs2_mount(void);
int oafs2_lookup(const char *path);
long oafs2_read(int ino, unsigned long offset, void *buf, unsigned long len);
long oafs2_readdir(int ino, unsigned long index, oa_oafs2_dirent_t *out);
int oafs2_stat(int ino, oa_oafs2_stat_t *out);

#endif
