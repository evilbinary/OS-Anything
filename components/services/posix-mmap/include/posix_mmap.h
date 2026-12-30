/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#ifndef OA_POSIX_MMAP_H
#define OA_POSIX_MMAP_H

int posix_mmap_init(void);
void posix_mmap_cleanup(int pid);
void posix_mmap_fork(int parent, int child);
void posix_mmap_fork_map(int parent, int child, const int *fd_map);
long posix_mmap_map(long addr, long len, long prot, long flags, long fd,
                    long off);
long posix_mmap_munmap(long addr, long len, long a2, long a3, long a4,
                       long a5);
long posix_mmap_mprotect(long addr, long len, long prot, long a3, long a4,
                         long a5);
long posix_mmap_msync(long addr, long len, long a2, long a3, long a4,
                      long a5);

#endif /* OA_POSIX_MMAP_H */
