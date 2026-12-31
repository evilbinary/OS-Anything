/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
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
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} oa_oafs2_stat_t;

typedef struct {
    int type;
    char name[OA_OAFS2_NAME_MAX + 1];
} oa_oafs2_dirent_t;

int oafs2_mount(int dev);
int oafs2_lookup(const char *path);
int oafs2_lookup_parent(const char *path, int *parent, char *name,
                        unsigned long len);
long oafs2_read(int ino, unsigned long offset, void *buf, unsigned long len);
long oafs2_write(int ino, unsigned long offset, const void *buf,
                 unsigned long len);
int oafs2_truncate(int ino, unsigned long size);
int oafs2_create_file(int parent, const char *name, int *ino_out);
int oafs2_mkdir(int parent, const char *name, int *ino_out);
int oafs2_unlink(int parent, const char *name);
int oafs2_rmdir(int parent, const char *name);
long oafs2_readdir(int ino, unsigned long index, oa_oafs2_dirent_t *out);
int oafs2_stat(int ino, oa_oafs2_stat_t *out);

#endif
