/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#include "posix_mmap.h"
#include "posix_core.h"
#include "posix_pipe.h"
#include "aspace.h"
#include "pmm.h"
#include "process.h"
#include "vfs.h"
#include "usercopy.h"

void *memset(void *dst, int c, unsigned long n);

#define OA_POSIX_MMAP_BASE 0x48600000UL
#define OA_POSIX_MMAP_END 0x48800000UL


void posix_mmap_cleanup(int pid) {
    if (!posix_core_pid_valid(pid)) {
        return;
    }
    for (int i = 0; i < OA_POSIX_MMAP_META_MAX; i++) {
        if (P_MMAP_META(pid)[i].used) {
            if (P_MMAP_META(pid)[i].fd >= 0) {
                vfs_close(pid, P_MMAP_META(pid)[i].fd);
            }
            P_MMAP_META(pid)[i].used = 0;
        }
    }
}

static unsigned long posix_mmap_fill(oa_aspace_t space, unsigned long va) {
    (void)space;
    int pid = process_current();
    if (!posix_core_pid_valid(pid)) {
        return 0;
    }
    for (int i = 0; i < OA_POSIX_MMAP_META_MAX; i++) {
        oa_posix_mmap_meta_t *meta = &P_MMAP_META(pid)[i];
        if (!meta->used || !meta->demand) {
            continue;
        }
        if (va >= meta->va && va < meta->va + meta->size) {
            unsigned long file_off = meta->off + (va - meta->va);
            return vfs_cache_get(pid, meta->fd, file_off);
        }
    }
    return 0;
}

long posix_mmap_map(long addr, long len, long prot, long flags, long fd, long off) {
    (void)addr;
    if (len <= 0) {
        len = 4096;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_POSIX_MMAP_END - OA_POSIX_MMAP_BASE - 4095UL) {
        return -22;
    }
    unsigned long pages = (size + 4095UL) / 4096UL;
    if (fd < 0) {
        unsigned long va = aspace_mmap_alloc(aspace_current(), pages);
        return va ? (long)va : -1;
    }
    int shared = (flags & OA_MAP_SHARED) != 0;
    if (off < 0 || (off & 0xFFFUL) ||
        (prot != OA_PROT_READ &&
         prot != (OA_PROT_READ | OA_PROT_WRITE))) {
        return -22;
    }
    int pid = process_current();
    if (!posix_core_pid_valid(pid) || posix_pipe_is_fd((int)fd) ||
        !vfs_fd_valid(pid, (int)fd)) {
        return -22;
    }
    int meta_index = -1;
    for (int i = 0; i < OA_POSIX_MMAP_META_MAX; i++) {
        if (!P_MMAP_META(pid)[i].used) {
            meta_index = i;
            break;
        }
    }
    if (meta_index < 0) {
        return -1;
    }
    int dupfd = vfs_dup(pid, pid, (int)fd);
    if (dupfd < 0) {
        return -1;
    }
    unsigned long va = aspace_mmap_alloc(aspace_current(), pages);
    if (!va) {
        vfs_close(pid, dupfd);
        return -1;
    }
    long saved = vfs_seek(pid, (int)fd, 0, OA_VFS_SEEK_CUR);
    long fsize = vfs_seek(pid, (int)fd, 0, OA_VFS_SEEK_END);
    if (fsize < 0) {
        vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
        aspace_unmap(aspace_current(), va, size);
        vfs_close(pid, dupfd);
        return -1;
    }
    int demand = (prot & OA_PROT_WRITE) == 0;
    if (demand) {
        if (aspace_protect(aspace_current(), va, size, (unsigned long)prot) != 0) {
            vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
            aspace_unmap(aspace_current(), va, size);
            vfs_close(pid, dupfd);
            return -1;
        }
        vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
    } else {
        unsigned long done = 0;
        while (done < size) {
            void *page = pmm_alloc();
            if (!page) {
                break;
            }
            memset(page, 0, 4096);
            unsigned long file_off = (unsigned long)off + done;
            if (file_off < (unsigned long)fsize) {
                vfs_seek(pid, (int)fd, (long)file_off, OA_VFS_SEEK_SET);
                unsigned long want = 4096;
                if (want > (unsigned long)fsize - file_off) {
                    want = (unsigned long)fsize - file_off;
                }
                if (vfs_read(pid, (int)fd, page, want) < 0) {
                    pmm_free(page);
                    break;
                }
            }
            if (aspace_map(aspace_current(), va + done, (unsigned long)page,
                           4096, 0) != 0) {
                pmm_free(page);
                break;
            }
            done += 4096;
        }
        vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
        if (done != size) {
            if (done > 0) {
                aspace_unmap(aspace_current(), va, done);
            }
            vfs_close(pid, dupfd);
            return -1;
        }
        if (aspace_protect(aspace_current(), va, size, (unsigned long)prot) != 0) {
            aspace_unmap(aspace_current(), va, size);
            vfs_close(pid, dupfd);
            return -1;
        }
        if ((prot & OA_PROT_WRITE) && !shared) {
            aspace_mmap_private(aspace_current(), va, size);
        }
    }
    oa_posix_mmap_meta_t *meta = &P_MMAP_META(pid)[meta_index];
    meta->used = 1;
    meta->va = va;
    meta->size = size;
    meta->off = (unsigned long)off;
    meta->fsize = (unsigned long)fsize;
    meta->fd = dupfd;
    meta->writable = shared && ((prot & OA_PROT_WRITE) != 0);
    meta->demand = demand;
    return (long)va;
}

long posix_mmap_mprotect(long addr, long len, long prot, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return -22;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_POSIX_MMAP_END - OA_POSIX_MMAP_BASE) {
        return -22;
    }
    size = (size + 4095UL) & ~4095UL;
    return aspace_protect(aspace_current(), (unsigned long)addr, size,
                          (unsigned long)prot);
}

static void mmap_meta_writeback_range(int pid, oa_posix_mmap_meta_t *meta,
                                      unsigned long va, unsigned long size) {
    if (!meta->writable) {
        return;
    }
    for (unsigned long offset = 0; offset < size; offset += 4096) {
        unsigned long file_off = meta->off + (va - meta->va) + offset;
        if (file_off >= meta->fsize) {
            break;
        }
        unsigned long want = 4096;
        if (want > meta->fsize - file_off) {
            want = meta->fsize - file_off;
        }
        vfs_seek(pid, meta->fd, (long)file_off, OA_VFS_SEEK_SET);
        vfs_write(pid, meta->fd, (void *)(va + offset), want);
    }
}

static void mmap_meta_writeback(int pid, unsigned long va, unsigned long size) {
    if (!posix_core_pid_valid(pid)) {
        return;
    }
    for (int i = 0; i < OA_POSIX_MMAP_META_MAX; i++) {
        oa_posix_mmap_meta_t *meta = &P_MMAP_META(pid)[i];
        if (!meta->used || meta->va != va || meta->size != size) {
            continue;
        }
        mmap_meta_writeback_range(pid, meta, meta->va, meta->size);
        if (meta->fd >= 0) {
            vfs_close(pid, meta->fd);
        }
        meta->used = 0;
    }
}

long posix_mmap_msync(long addr, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return -22;
    }
    unsigned long size = ((unsigned long)len + 4095UL) & ~4095UL;
    unsigned long va = (unsigned long)addr;
    if ((va & 0xFFFUL) || va < OA_POSIX_MMAP_BASE ||
        va + size > OA_POSIX_MMAP_END) {
        return -22;
    }
    int pid = process_current();
    if (!posix_core_pid_valid(pid)) {
        return -22;
    }
    for (int i = 0; i < OA_POSIX_MMAP_META_MAX; i++) {
        oa_posix_mmap_meta_t *meta = &P_MMAP_META(pid)[i];
        if (!meta->used) {
            continue;
        }
        if (va >= meta->va && va + size <= meta->va + meta->size) {
            mmap_meta_writeback_range(pid, meta, va, size);
            return 0;
        }
    }
    return -22;
}

long posix_mmap_munmap(long addr, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return -22;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_POSIX_MMAP_END - OA_POSIX_MMAP_BASE) {
        return -22;
    }
    size = (size + 4095UL) & ~4095UL;
    unsigned long va = (unsigned long)addr;
    if ((va & 0xFFFUL) || va < OA_POSIX_MMAP_BASE ||
        va + size > OA_POSIX_MMAP_END) {
        return -22;
    }
    mmap_meta_writeback(process_current(), va, size);
    return aspace_unmap(aspace_current(), va, size);
}


int posix_mmap_init(void) {
    aspace_set_fill(posix_mmap_fill);
    return 0;
}

void posix_mmap_fork(int parent, int child) {
    if (!posix_core_pid_valid(parent) || !posix_core_pid_valid(child)) {
        return;
    }
    for (int i = 0; i < OA_POSIX_MMAP_META_MAX; i++) {
        oa_posix_mmap_meta_t *meta = &P_MMAP_META(parent)[i];
        if (!meta->used) {
            continue;
        }
        int dup = vfs_dup(parent, child, meta->fd);
        if (dup >= 0) {
            P_MMAP_META(child)[i] = *meta;
            P_MMAP_META(child)[i].fd = dup;
        }
    }
}
