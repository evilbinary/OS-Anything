/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Backend-independent POSIX mmap emulation on top of oa_mmap_file/oa_munmap.
 * File-backed mappings prefill an anonymous region and flush MAP_SHARED
 * writeback on msync/munmap.
 */

#include "libuser.h"
#include "libuser_fd.h"

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

#define OA_FILE_MAP_MAX 8
#define OA_DEVICE_MAP_MAX 64
#define OA_PAGE_SIZE 4096UL
#define OA_MAP_SHARED_BIT 1
#define OA_MAP_FIXED_BIT 0x10

typedef struct {
    int used;
    void *addr;
    unsigned long len;
    int fd;
    long long off;
    unsigned long write_len;
    int shared;
} oa_file_map_t;

typedef struct {
    int used;
    int fd;
    const oa_fd_ops_t *ops;
    void *priv;
    void *addr;
    unsigned long len;
} oa_device_map_t;

static oa_file_map_t g_file_maps[OA_FILE_MAP_MAX];
static oa_device_map_t g_device_maps[OA_DEVICE_MAP_MAX];

static int oa_device_map_add(oa_fd_t *f, int fd, void *addr,
                             unsigned long len) {
    for (int i = 0; i < OA_DEVICE_MAP_MAX; i++) {
        if (g_device_maps[i].used) {
            continue;
        }
        oa_device_map_t *m = &g_device_maps[i];
        m->used = 1;
        m->fd = fd;
        m->ops = f->ops;
        m->priv = f->priv;
        m->addr = addr;
        m->len = len;
        return 1;
    }
    return 0;
}

void oa_mmap_forget_fd(int fd) {
    for (int i = 0; i < OA_DEVICE_MAP_MAX; i++) {
        if (g_device_maps[i].used && g_device_maps[i].fd == fd) {
            g_device_maps[i].used = 0;
        }
    }
}

static int oa_device_map_remove(void *addr, unsigned long len,
                                long *out_rc) {
    if (!addr || len == 0 || !out_rc) {
        return 0;
    }
    unsigned long start = (unsigned long)addr;
    for (int i = 0; i < OA_DEVICE_MAP_MAX; i++) {
        oa_device_map_t *m = &g_device_maps[i];
        if (!m->used) {
            continue;
        }
        unsigned long base = (unsigned long)m->addr;
        unsigned long end = base + m->len;
        if (start < base || start >= end) {
            continue;
        }
        long rc = 0;
        oa_fd_t *f = oa_fd_slot(m->fd);
        if (f && f->ops == m->ops && f->priv == m->priv &&
            f->ops && f->ops->munmap) {
            rc = f->ops->munmap(f, addr, len);
        }
        if (start == base && len >= m->len) {
            m->used = 0;
        }
        *out_rc = rc < 0 ? rc : 0;
        return 1;
    }
    return 0;
}

static int oa_file_map_flush(oa_file_map_t *m) {
    if (!m || !m->used || !m->shared || m->write_len == 0) {
        return 0;
    }
    long saved = oa_lseek(m->fd, 0, 1);
    if (saved < 0) {
        return (int)saved;
    }
    long pos = oa_lseek(m->fd, (long)m->off, 0);
    if (pos < 0) {
        (void)oa_lseek(m->fd, saved, 0);
        return (int)pos;
    }
    const unsigned char *src = (const unsigned char *)m->addr;
    unsigned long done = 0;
    int result = 0;
    while (done < m->write_len) {
        long n = oa_write(m->fd, src + done, m->write_len - done);
        if (n <= 0) {
            result = n < 0 ? (int)n : -5;
            break;
        }
        done += (unsigned long)n;
    }
    (void)oa_lseek(m->fd, saved, 0);
    return result;
}

static void oa_file_map_remove(void *addr, unsigned long len) {
    for (int i = 0; i < OA_FILE_MAP_MAX; i++) {
        oa_file_map_t *m = &g_file_maps[i];
        if (!m->used) {
            continue;
        }
        unsigned long base = (unsigned long)m->addr;
        unsigned long end = base + m->len;
        unsigned long qbase = (unsigned long)addr;
        unsigned long qend = qbase + len;
        if (qend > base && qbase < end) {
            if (qbase <= base && qend >= end) {
                (void)oa_file_map_flush(m);
                m->used = 0;
            }
        }
    }
}

static long oa_mmap_fixed(void *addr, unsigned long len, int prot, int flags,
                          int fd, long long off) {
    if (((unsigned long)addr & (OA_PAGE_SIZE - 1UL)) != 0 || off < 0) {
        return -22;
    }
    unsigned long map_len =
        (len + OA_PAGE_SIZE - 1UL) & ~(OA_PAGE_SIZE - 1UL);
    if (map_len < len || map_len == 0 ||
        map_len > 64UL * 1024UL * 1024UL) {
        return -12;
    }
    /* The EL0 mmap window only supports in-place remapping of a range that
     * is already reserved by an earlier anonymous/file emulation mapping. */
    long prc = oa_mprotect(addr, map_len, OA_PROT_READ | OA_PROT_WRITE);
    if (prc < 0) {
        return prc;
    }
    unsigned char *dst = (unsigned char *)addr;
    unsigned long done = 0;
    long saved = -1;
    (void)flags;
    if (fd >= 0) {
        saved = oa_lseek(fd, 0, 1);
        if (saved < 0) {
            return saved;
        }
        long pos = oa_lseek(fd, (long)off, 0);
        if (pos < 0) {
            (void)oa_lseek(fd, saved, 0);
            return pos;
        }
        while (done < map_len) {
            long n = oa_read(fd, dst + done, map_len - done);
            if (n < 0) {
                (void)oa_lseek(fd, saved, 0);
                return n;
            }
            if (n == 0) {
                break;
            }
            done += (unsigned long)n;
        }
        (void)oa_lseek(fd, saved, 0);
    }
    if (done < map_len) {
        memset(dst + done, 0, map_len - done);
    }
    int target_prot = prot ? prot : (OA_PROT_READ | OA_PROT_WRITE);
    if (target_prot != (OA_PROT_READ | OA_PROT_WRITE)) {
        prc = oa_mprotect(addr, map_len, target_prot);
        if (prc < 0) {
            return prc;
        }
    }
    return (long)(unsigned long)addr;
}

__attribute__((weak)) long oa_mmap_native(void *addr, unsigned long len,
                                          int prot, int flags, int fd,
                                          long long off) {
    (void)addr;
    (void)len;
    (void)prot;
    (void)flags;
    (void)fd;
    (void)off;
    return -38;
}

long oa_mmap_ex(void *addr, unsigned long len, int prot, int flags,
                int fd, long long off) {
    if (len == 0) {
        return -22;
    }
    if (addr) {
        if ((flags & OA_MAP_FIXED_BIT) == 0) {
            return -95;
        }
        return oa_mmap_fixed(addr, len, prot, flags, fd, off);
    }
    if (fd >= 0) {
        oa_fd_t *f = oa_fd_slot(fd);
        if (f && f->ops && f->ops->mmap) {
            long vaddr = f->ops->mmap(f, len, prot, flags, off);
            if (vaddr <= 0) {
                return vaddr < 0 ? vaddr : -12;
            }
            if (!oa_device_map_add(f, fd, (void *)vaddr, len)) {
                if (f->ops->munmap) {
                    (void)f->ops->munmap(f, (void *)vaddr, len);
                }
                return -12;
            }
            return vaddr;
        }
    }
    long native = oa_mmap_native(addr, len, prot, flags, fd, off);
    if (native != -38) {
        return native;
    }
    if (fd >= 0) {
        if (off < 0 || ((unsigned long)off & (OA_PAGE_SIZE - 1UL)) != 0) {
            return -22;
        }
        int shared = (flags & OA_MAP_SHARED_BIT) != 0;
        long va = oa_mmap_file(-1, len, 0, OA_PROT_READ | OA_PROT_WRITE);
        if (va <= 0) {
            return va < 0 ? va : -12;
        }
        long saved = oa_lseek(fd, 0, 1);
        if (saved < 0) {
            (void)oa_munmap((void *)va, len);
            return saved;
        }
        oa_stat_t st;
        unsigned long fsize = 0;
        if (oa_fstat(fd, &st) >= 0) {
            fsize = st.size;
        }
        long pos = oa_lseek(fd, (long)off, 0);
        if (pos < 0) {
            (void)oa_lseek(fd, saved, 0);
            (void)oa_munmap((void *)va, len);
            return pos;
        }
        unsigned char *dst = (unsigned char *)va;
        unsigned long done = 0;
        while (done < len) {
            long n = oa_read(fd, dst + done, len - done);
            if (n < 0) {
                (void)oa_lseek(fd, saved, 0);
                (void)oa_munmap((void *)va, len);
                return n;
            }
            if (n == 0) {
                break;
            }
            done += (unsigned long)n;
        }
        (void)oa_lseek(fd, saved, 0);
        if (shared) {
            for (int i = 0; i < OA_FILE_MAP_MAX; i++) {
                if (!g_file_maps[i].used) {
                    oa_file_map_t *m = &g_file_maps[i];
                    m->used = 1;
                    m->addr = (void *)va;
                    m->len = len;
                    m->fd = fd;
                    m->off = off;
                    m->shared = 1;
                    unsigned long uoff = (unsigned long)off;
                    unsigned long avail = fsize > uoff ? fsize - uoff : 0;
                    m->write_len = len < avail ? len : avail;
                    break;
                }
            }
        }
        if (prot != (OA_PROT_READ | OA_PROT_WRITE)) {
            long prc = oa_mprotect((void *)va, len, prot);
            if (prc < 0 && prc != -95 && prc != -38) {
                oa_file_map_remove((void *)va, len);
                (void)oa_munmap((void *)va, len);
                return prc;
            }
        }
        return va;
    }
    long va = oa_mmap_file(fd, len, (unsigned long)off,
                           prot ? prot : (OA_PROT_READ | OA_PROT_WRITE));
    return va <= 0 ? (va < 0 ? va : -12) : va;
}

long oa_munmap_ex(void *addr, unsigned long len) {
    if (!addr || len == 0) {
        return -22;
    }
    long vrc = 0;
    if (oa_device_map_remove(addr, len, &vrc)) {
        return vrc;
    }
    oa_file_map_remove(addr, len);
    long rc = oa_munmap(addr, len);
    if (rc == -95 || rc == -38) {
        return 0;
    }
    return rc;
}

long oa_mprotect_ex(void *addr, unsigned long len, int prot) {
    if (!addr || len == 0) {
        return -22;
    }
    long rc = oa_mprotect(addr, len, prot);
    if (rc == -95 || rc == -38) {
        return 0;
    }
    return rc;
}

long oa_msync_ex(void *addr, unsigned long len, int flags) {
    (void)flags;
    if (!addr || len == 0) {
        return -22;
    }
    int rc = 0;
    long krc = oa_msync(addr, len);
    if (krc < 0 && krc != -95 && krc != -38) {
        rc = (int)krc;
    }
    unsigned long qbase = (unsigned long)addr;
    unsigned long qend = qbase + len;
    for (int i = 0; i < OA_FILE_MAP_MAX; i++) {
        oa_file_map_t *m = &g_file_maps[i];
        if (!m->used) {
            continue;
        }
        unsigned long base = (unsigned long)m->addr;
        unsigned long end = base + m->len;
        if (qend > base && qbase < end) {
            int frc = oa_file_map_flush(m);
            if (frc < 0 && rc == 0) {
                rc = frc;
            }
        }
    }
    return rc;
}
