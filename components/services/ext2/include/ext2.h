/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_EXT2_H
#define OA_EXT2_H

#define OA_EXT2_TYPE_FILE 1
#define OA_EXT2_TYPE_DIR 2
#define OA_EXT2_NAME_MAX 31

typedef struct {
    int type;
    unsigned int size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} oa_ext2_stat_t;

typedef struct {
    int type;
    char name[OA_EXT2_NAME_MAX + 1];
} oa_ext2_dirent_t;

int ext2_mount(int dev);
int ext2_lookup(const char *path);
int ext2_lookup_parent(const char *path, int *parent, char *name,
                       unsigned long len);
long ext2_read(int ino, unsigned long offset, void *buf, unsigned long len);
long ext2_write(int ino, unsigned long offset, const void *buf,
                unsigned long len);
int ext2_truncate(int ino, unsigned long size);
int ext2_create_file(int parent, const char *name);
int ext2_mkdir(int parent, const char *name);
int ext2_unlink(int parent, const char *name);
int ext2_rmdir(int parent, const char *name);
long ext2_readdir(int ino, unsigned long index, oa_ext2_dirent_t *out);
int ext2_stat(int ino, oa_ext2_stat_t *out);
int ext2_chmod(int ino, unsigned int mode);
int ext2_chown(int ino, int uid, int gid);

#endif
