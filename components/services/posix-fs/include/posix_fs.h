/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_POSIX_FS_H
#define OA_POSIX_FS_H

int posix_fs_init(void);
void posix_fs_cleanup(int pid);
long posix_fs_open(long path, long flags, long a2, long a3, long a4,
                   long a5);
long posix_fs_read(long fd, long buf, long len, long a3, long a4, long a5);
long posix_fs_write(long fd, long buf, long len, long a3, long a4, long a5);
long posix_fs_close(long fd, long a1, long a2, long a3, long a4, long a5);
long posix_fs_lseek(long fd, long offset, long whence, long a3, long a4,
                    long a5);
long posix_fs_unlink(long path, long a1, long a2, long a3, long a4,
                     long a5);
long posix_fs_mkdir(long path, long mode, long a2, long a3, long a4,
                    long a5);
long posix_fs_stat(long path, long out, long a2, long a3, long a4, long a5);
long posix_fs_getdents(long fd, long buf, long len, long a3, long a4,
                       long a5);
long posix_fs_rmdir(long path, long a1, long a2, long a3, long a4, long a5);
long posix_fs_chdir(long path, long a1, long a2, long a3, long a4, long a5);
long posix_fs_getcwd(long buf, long len, long a2, long a3, long a4,
                     long a5);
long posix_fs_dup(long oldfd, long a1, long a2, long a3, long a4, long a5);
long posix_fs_dup2(long oldfd, long newfd, long a2, long a3, long a4,
                   long a5);
long posix_fs_fstat(long fd, long buf, long a2, long a3, long a4, long a5);

#endif /* OA_POSIX_FS_H */
