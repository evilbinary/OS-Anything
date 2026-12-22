/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * Optional 4 KiB shared-memory bulk transfer helpers for the fs.v1 IPC
 * binding.  Small transfers keep using the public fs_read/fs_write ABI.
 */

#ifndef OA_FS_BULK_H
#define OA_FS_BULK_H

long fs_bulk_read(int fd, void *buf, unsigned long len);
long fs_bulk_write(int fd, const void *buf, unsigned long len);
long fs_bulk_fat_info(unsigned int out[8]);
void fs_bulk_reset(void);

#endif /* OA_FS_BULK_H */
