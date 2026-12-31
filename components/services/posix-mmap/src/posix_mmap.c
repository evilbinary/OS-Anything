/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Shared POSIX mmap implementation.  Backend state is obtained through
 * weak process-model hooks so monolithic/process-mt and legacy process.v1
 * kernels use the same mapping, sharing, fork and writeback semantics.
 */

#include "posix_mmap.h"
#include "aspace.h"
#include "pmm.h"
#include "vfs.h"

void *memset(void *dst, int c, unsigned long n);

#define OA_MMAP_PAGE_SIZE 4096UL
#define OA_MMAP_MAP_SHARED 0x01
#define OA_MMAP_MAP_PRIVATE 0x02
#define OA_MMAP_MAP_ANONYMOUS 0x20
#define OA_MMAP_META_MAX 16

#define OA_MMAP_EACCES (-13)
#define OA_MMAP_EFAULT (-14)
#define OA_MMAP_EINVAL (-22)
#define OA_MMAP_ENOMEM (-12)
#define OA_MMAP_ENOTSUP (-95)

typedef struct {
    int used;
    int pid;
    unsigned long va;
    unsigned long len;
    unsigned long off;
    unsigned long fsize;
    int fd;
    int prot;
} posix_mmap_meta_t;

static posix_mmap_meta_t g_maps[OA_MMAP_META_MAX];

/* Resolved when the selected kernel's process component is linked. */
extern int process_mt_current(void) __attribute__((weak));
extern void *process_mt_aspace(int pid) __attribute__((weak));
extern int process_current(void) __attribute__((weak));
extern void *process_aspace(int pid) __attribute__((weak));

static int mmap_current_pid(void) {
    if (process_mt_current) {
        return process_mt_current();
    }
    if (process_current) {
        return process_current();
    }
    return 0;
}

static void *mmap_space_of(int pid) {
    if (process_mt_aspace) {
        return process_mt_aspace(pid);
    }
    if (process_aspace) {
        return process_aspace(pid);
    }
    return 0;
}

static int align_len(long len, unsigned long *out) {
    if (len <= 0) {
        return OA_MMAP_EINVAL;
    }
    unsigned long size = (unsigned long)len;
    if (size > ~0UL - (OA_MMAP_PAGE_SIZE - 1UL)) {
        return OA_MMAP_ENOMEM;
    }
    size = (size + OA_MMAP_PAGE_SIZE - 1UL) & ~(OA_MMAP_PAGE_SIZE - 1UL);
    if (size == 0) {
        return OA_MMAP_EINVAL;
    }
    *out = size;
    return 0;
}

static int check_prot(long raw, unsigned long *out) {
    unsigned long prot = (unsigned long)raw;
    if (prot & ~(OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC)) {
        return OA_MMAP_EINVAL;
    }
    if ((prot & (OA_PROT_WRITE | OA_PROT_EXEC)) ==
        (OA_PROT_WRITE | OA_PROT_EXEC)) {
        return OA_MMAP_ENOTSUP;
    }
    *out = prot;
    return 0;
}

static int flush_meta(posix_mmap_meta_t *m, unsigned long va,
                      unsigned long len) {
    if (!m || !m->used || !(m->prot & OA_PROT_WRITE)) {
        return 0;
    }
    unsigned long start = va > m->va ? va : m->va;
    unsigned long mend = m->va + m->len;
    unsigned long end = va + len < mend ? va + len : mend;
    if (start >= end) {
        return 0;
    }
    void *space = mmap_space_of(m->pid);
    if (!space) {
        return OA_MMAP_EINVAL;
    }
    int result = 0;
    for (unsigned long cur = start; cur < end; cur += OA_MMAP_PAGE_SIZE) {
        unsigned long off = m->off + (cur - m->va);
        if (off >= m->fsize) {
            continue;
        }
        unsigned long want = OA_MMAP_PAGE_SIZE;
        if (off + want > m->fsize) {
            want = m->fsize - off;
        }
        if (cur + want > end) {
            want = end - cur;
        }
        unsigned long pa = aspace_translate(space, cur);
        if (!pa) {
            continue;
        }
        if (vfs_seek(m->pid, m->fd, (long)off, OA_VFS_SEEK_SET) < 0) {
            if (result == 0) {
                result = -5;
            }
            continue;
        }
        long n = vfs_write(m->pid, m->fd, (const void *)pa, want);
        if (n < 0 && result == 0) {
            result = (int)n;
        } else if (n >= 0 && (unsigned long)n < want && result == 0) {
            result = -5;
        }
    }
    if (result == 0) {
        (void)vfs_fsync(m->pid, m->fd);
    }
    return result;
}

static void release_meta(posix_mmap_meta_t *m, int flush) {
    if (!m || !m->used) {
        return;
    }
    if (flush) {
        (void)flush_meta(m, m->va, m->len);
    }
    if (m->fd >= 0 && m->pid > 0 && vfs_fd_valid(m->pid, m->fd)) {
        (void)vfs_close(m->pid, m->fd);
    }
    memset(m, 0, sizeof(*m));
    m->fd = -1;
}

int posix_mmap_init(void) {
    memset(g_maps, 0, sizeof(g_maps));
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        g_maps[i].fd = -1;
    }
    return 0;
}

void posix_mmap_cleanup(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        if (g_maps[i].used && g_maps[i].pid == pid) {
            release_meta(&g_maps[i], 1);
        }
    }
}

void posix_mmap_fork_map(int parent, int child, const int *fd_map) {
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        posix_mmap_meta_t *src = &g_maps[i];
        if (!src->used || src->pid != parent) {
            continue;
        }
        if (src->prot & OA_PROT_WRITE) {
            (void)flush_meta(src, src->va, src->len);
        }
        int slot = -1;
        for (int j = 0; j < OA_MMAP_META_MAX; j++) {
            if (!g_maps[j].used) {
                slot = j;
                break;
            }
        }
        if (slot < 0) {
            break;
        }
        int child_fd = -1;
        if (fd_map && src->fd >= 0 && src->fd < 32) {
            child_fd = fd_map[src->fd];
        }
        if (child_fd < 0) {
            child_fd = vfs_dup(parent, child, src->fd);
        }
        if (child_fd < 0) {
            continue;
        }
        g_maps[slot] = *src;
        g_maps[slot].pid = child;
        g_maps[slot].fd = child_fd;
    }
}

void posix_mmap_fork(int parent, int child) {
    posix_mmap_fork_map(parent, child, 0);
}

long posix_mmap_map(long addr, long len, long prot_arg, long flags,
                    long fd, long off) {
    (void)addr;
    unsigned long size = 0;
    int rc = align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    int shared = (flags & OA_MMAP_MAP_SHARED) != 0;
    int private = (flags & OA_MMAP_MAP_PRIVATE) != 0;
    if (shared == private) {
        if (flags != 0) {
            return OA_MMAP_EINVAL;
        }
        private = 1;
    }
    unsigned long prot = 0;
    rc = check_prot(prot_arg, &prot);
    if (rc != 0) {
        return rc;
    }
    int is_anon = (flags & OA_MMAP_MAP_ANONYMOUS) != 0 || fd < 0;
    if (is_anon && flags == 0 && prot_arg == 0) {
        prot = OA_PROT_READ | OA_PROT_WRITE;
    }
    int pid = mmap_current_pid();
    if (pid <= 0) {
        return OA_MMAP_EINVAL;
    }
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_MMAP_EINVAL;
    }
    unsigned long pages = size / OA_MMAP_PAGE_SIZE;
    unsigned long va = aspace_mmap_alloc(space, pages);
    if (!va) {
        return OA_MMAP_ENOMEM;
    }
    if (is_anon) {
        if (shared) {
            for (unsigned long i = 0; i < pages; i++) {
                void *page = pmm_alloc();
                if (!page) {
                    (void)aspace_unmap(space, va, size);
                    return OA_MMAP_ENOMEM;
                }
                memset(page, 0, OA_MMAP_PAGE_SIZE);
                rc = aspace_map_page(space,
                                          va + i * OA_MMAP_PAGE_SIZE,
                                          (unsigned long)page, prot, 1);
                if (rc != 0) {
                    pmm_free(page);
                    (void)aspace_unmap(space, va, size);
                    return rc;
                }
            }
        } else {
            rc = aspace_mmap_private(space, va, size);
            if (rc != 0) {
                (void)aspace_unmap(space, va, size);
                return rc;
            }
            rc = aspace_protect(space, va, size, prot);
            if (rc != 0) {
                (void)aspace_unmap(space, va, size);
                return rc;
            }
        }
        return (long)va;
    }
    if (off < 0 || (((unsigned long)off) & (OA_MMAP_PAGE_SIZE - 1UL))) {
        (void)aspace_unmap(space, va, size);
        return OA_MMAP_EINVAL;
    }
    int oflags = 0;
    rc = vfs_fd_flags(pid, (int)fd, &oflags);
    if (rc != 0) {
        (void)aspace_unmap(space, va, size);
        return rc;
    }
    oa_vfs_stat_t st;
    rc = vfs_fstat(pid, (int)fd, &st);
    if (rc != 0) {
        (void)aspace_unmap(space, va, size);
        return rc;
    }
    if (st.type != OA_VFS_TYPE_FILE) {
        (void)aspace_unmap(space, va, size);
        return OA_MMAP_EACCES;
    }
    int acc = oflags & OA_VFS_O_ACCMODE;
    if ((prot & OA_PROT_READ) && acc == OA_VFS_O_WRONLY) {
        (void)aspace_unmap(space, va, size);
        return OA_MMAP_EACCES;
    }
    if ((prot & OA_PROT_WRITE) && shared && acc == OA_VFS_O_RDONLY) {
        (void)aspace_unmap(space, va, size);
        return OA_MMAP_EACCES;
    }
    unsigned long fsize = st.size;
    if (!shared) {
        long saved = vfs_seek(pid, (int)fd, 0, OA_VFS_SEEK_CUR);
        if (saved < 0) {
            (void)aspace_unmap(space, va, size);
            return saved;
        }
        for (unsigned long i = 0; i < pages; i++) {
            void *page = pmm_alloc();
            if (!page) {
                (void)vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
                (void)aspace_unmap(space, va, size);
                return OA_MMAP_ENOMEM;
            }
            memset(page, 0, OA_MMAP_PAGE_SIZE);
            unsigned long foff = (unsigned long)off + i * OA_MMAP_PAGE_SIZE;
            if (foff < fsize) {
                unsigned long want = fsize - foff;
                if (want > OA_MMAP_PAGE_SIZE) {
                    want = OA_MMAP_PAGE_SIZE;
                }
                if (vfs_seek(pid, (int)fd, (long)foff,
                             OA_VFS_SEEK_SET) < 0) {
                    pmm_free(page);
                    (void)vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
                    (void)aspace_unmap(space, va, size);
                    return OA_MMAP_EACCES;
                }
                unsigned long got = 0;
                while (got < want) {
                    long n = vfs_read(pid, (int)fd,
                                      (unsigned char *)page + got,
                                      want - got);
                    if (n <= 0) {
                        break;
                    }
                    got += (unsigned long)n;
                }
            }
            rc = aspace_map_page(space, va + i * OA_MMAP_PAGE_SIZE,
                                      (unsigned long)page, prot, 0);
            if (rc != 0) {
                pmm_free(page);
                (void)vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
                (void)aspace_unmap(space, va, size);
                return rc;
            }
        }
        (void)vfs_seek(pid, (int)fd, saved, OA_VFS_SEEK_SET);
        return (long)va;
    }
    int hfd = vfs_dup(pid, pid, (int)fd);
    if (hfd < 0) {
        (void)aspace_unmap(space, va, size);
        return hfd == -24 ? OA_MMAP_ENOMEM : hfd;
    }
    int slot = -1;
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        if (!g_maps[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        (void)vfs_close(pid, hfd);
        (void)aspace_unmap(space, va, size);
        return OA_MMAP_ENOMEM;
    }
    for (unsigned long i = 0; i < pages; i++) {
        unsigned long foff = (unsigned long)off + i * OA_MMAP_PAGE_SIZE;
        unsigned long pa = vfs_cache_get(pid, hfd, foff);
        if (!pa) {
            (void)vfs_close(pid, hfd);
            (void)aspace_unmap(space, va, size);
            return OA_MMAP_ENOMEM;
        }
        pmm_retain_page(pa);
        rc = aspace_map_page(space, va + i * OA_MMAP_PAGE_SIZE, pa,
                                  prot, 1);
        if (rc != 0) {
            pmm_release_page(pa);
            (void)vfs_close(pid, hfd);
            (void)aspace_unmap(space, va, size);
            return rc;
        }
    }
    posix_mmap_meta_t *m = &g_maps[slot];
    memset(m, 0, sizeof(*m));
    m->used = 1;
    m->pid = pid;
    m->va = va;
    m->len = size;
    m->off = (unsigned long)off;
    m->fsize = fsize;
    m->fd = hfd;
    m->prot = (int)prot;
    return (long)va;
}

long posix_mmap_munmap(long addr, long len, long a2, long a3, long a4,
                       long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || (((unsigned long)addr) & (OA_MMAP_PAGE_SIZE - 1UL))) {
        return OA_MMAP_EINVAL;
    }
    unsigned long size = 0;
    int rc = align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_MMAP_EINVAL;
    }
    int pid = mmap_current_pid();
    unsigned long va = (unsigned long)addr;
    unsigned long end = va + size;
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        posix_mmap_meta_t *m = &g_maps[i];
        if (!m->used || m->pid != pid) {
            continue;
        }
        unsigned long mend = m->va + m->len;
        if (end <= m->va || va >= mend) {
            continue;
        }
        (void)flush_meta(m, va, size);
        if (va <= m->va && end >= mend) {
            release_meta(m, 0);
        } else if (va <= m->va) {
            unsigned long cut = end - m->va;
            m->va = end;
            m->off += cut;
            m->len -= cut;
        } else if (end >= mend) {
            m->len = va - m->va;
        }
    }
    return (long)aspace_unmap(space, va, size);
}

long posix_mmap_mprotect(long addr, long len, long prot_arg, long a3,
                         long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || (((unsigned long)addr) & (OA_MMAP_PAGE_SIZE - 1UL))) {
        return OA_MMAP_EINVAL;
    }
    unsigned long size = 0;
    int rc = align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    unsigned long prot = 0;
    rc = check_prot(prot_arg, &prot);
    if (rc != 0) {
        return rc;
    }
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_MMAP_EINVAL;
    }
    rc = aspace_protect(space, (unsigned long)addr, size, prot);
    if (rc != 0) {
        return rc;
    }
    int pid = mmap_current_pid();
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        posix_mmap_meta_t *m = &g_maps[i];
        if (!m->used || m->pid != pid) {
            continue;
        }
        if ((unsigned long)addr <= m->va &&
            (unsigned long)addr + size >= m->va + m->len) {
            m->prot = (int)prot;
        }
    }
    return 0;
}

long posix_mmap_msync(long addr, long len, long a2, long a3, long a4,
                      long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || len <= 0) {
        return OA_MMAP_EINVAL;
    }
    unsigned long va = (unsigned long)addr;
    if (va & (OA_MMAP_PAGE_SIZE - 1UL)) {
        return OA_MMAP_EINVAL;
    }
    unsigned long size = 0;
    int rc = align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    int pid = mmap_current_pid();
    int result = 0;
    for (int i = 0; i < OA_MMAP_META_MAX; i++) {
        posix_mmap_meta_t *m = &g_maps[i];
        if (!m->used || m->pid != pid) {
            continue;
        }
        unsigned long mend = m->va + m->len;
        if (va + size <= m->va || va >= mend) {
            continue;
        }
        int frc = flush_meta(m, va, size);
        if (frc < 0 && result == 0) {
            result = frc;
        }
    }
    return result;
}
