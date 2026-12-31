/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_FAT32_H
#define OA_FAT32_H

#define OA_FAT32_TYPE_FILE 1
#define OA_FAT32_TYPE_DIR 2
#define OA_FAT32_NAME_MAX 31

typedef struct {
    int type;
    unsigned int size;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} oa_fat32_stat_t;

typedef struct {
    int type;
    char name[OA_FAT32_NAME_MAX + 1];
} oa_fat32_dirent_t;

int fat32_mount(int dev);
int fat32_lookup(const char *path);
int fat32_lookup_parent(const char *path, int *parent, char *name,
                        unsigned long len);
long fat32_read(int handle, unsigned long offset, void *buf, unsigned long len);
long fat32_write(int handle, unsigned long offset, const void *buf,
                 unsigned long len);
int fat32_truncate(int handle, unsigned long size);
int fat32_sync(int handle);
int fat32_info(unsigned int out[8]);
int fat32_create_file(int parent, const char *name);
int fat32_mkdir(int parent, const char *name);
int fat32_unlink(int parent, const char *name);
int fat32_rmdir(int parent, const char *name);
int fat32_rename(int old_parent, const char *old_name, int new_parent,
                 const char *new_name);
long fat32_readdir(int handle, unsigned long index, oa_fat32_dirent_t *out);
int fat32_stat(int handle, oa_fat32_stat_t *out);

#endif
