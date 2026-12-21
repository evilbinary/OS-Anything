/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Monolithic POSIX personality.  Registers anonymous memory-management and
 * file/descriptor handlers on mono.syscall.v1 using the per-process aspace
 * mmap region and the shared VFS ramfs core.
 */

#include "mono_posix.h"
#include "mono_syscall.h"
#include "aspace.h"
#include "pmm.h"
#include "process_mt.h"
#include "thread.h"
#include "usercopy.h"
#include "serial.h"
#include "string.h"
#include "runtime.h"
#include "vfs.h"

#define OA_POSIX_EACCES (-13)
#define OA_POSIX_EBADF (-9)
#define OA_POSIX_EFAULT (-14)
#define OA_POSIX_EINVAL (-22)
#define OA_POSIX_ENOMEM (-12)
#define OA_POSIX_ENOTSUP (-95)
#define OA_POSIX_EAGAIN (-11)
#define OA_POSIX_ENAMETOOLONG (-36)

#define OA_POSIX_PAGE_SIZE 4096UL
#define OA_POSIX_BRK_BYTES (1024UL * 1024UL)
#define OA_POSIX_BRK_SLOTS 4
#define OA_POSIX_PATH_MAX 160

typedef struct {
    oa_aspace_t space;
    unsigned long base;
    unsigned long current;
    unsigned long limit;
} mono_posix_brk_t;

static mono_posix_brk_t g_brk_slots[OA_POSIX_BRK_SLOTS];

static int mono_posix_from_user(void) {
    oa_thread_info_t info;
    oa_tid_t tid = thread_current();
    if (tid <= 0 || thread_info(tid, &info) != OA_THREAD_OK) {
        return 0;
    }
    return (info.flags & OA_THREAD_FLAG_USER) != 0;
}

static int mono_posix_copy_in(void *dst, long src, unsigned long len) {
    if (!dst || !src) {
        return OA_POSIX_EFAULT;
    }
    if (!mono_posix_from_user()) {
        const unsigned char *in = (const unsigned char *)(unsigned long)src;
        for (unsigned long i = 0; i < len; i++) {
            ((unsigned char *)dst)[i] = in[i];
        }
        return 0;
    }
    if (!user_range_ok((const void *)(unsigned long)src, len)) {
        return OA_POSIX_EFAULT;
    }
    if (copy_from_user(dst, (const void *)(unsigned long)src, len) != 0) {
        return OA_POSIX_EFAULT;
    }
    return 0;
}

static int mono_posix_copy_out(long dst, const void *src, unsigned long len) {
    if (!dst || !src) {
        return OA_POSIX_EFAULT;
    }
    if (!mono_posix_from_user()) {
        unsigned char *out = (unsigned char *)(unsigned long)dst;
        for (unsigned long i = 0; i < len; i++) {
            out[i] = ((const unsigned char *)src)[i];
        }
        return 0;
    }
    if (!user_range_ok((const void *)(unsigned long)dst, len)) {
        return OA_POSIX_EFAULT;
    }
    if (copy_to_user((void *)(unsigned long)dst, src, len) != 0) {
        return OA_POSIX_EFAULT;
    }
    return 0;
}

static int mono_posix_copy_path(char *dst, unsigned long cap, long src) {
    if (!dst || cap < 2 || !src) {
        return OA_POSIX_EINVAL;
    }
    if (mono_posix_from_user()) {
        for (unsigned long i = 0; i + 1 < cap; i++) {
            char c = 0;
            if (copy_from_user(&c,
                               (const void *)(unsigned long)(src + (long)i),
                               1) != 0) {
                return OA_POSIX_EFAULT;
            }
            dst[i] = c;
            if (c == 0) {
                return 0;
            }
        }
        dst[cap - 1] = 0;
        return OA_POSIX_ENAMETOOLONG;
    }
    const char *in = (const char *)(unsigned long)src;
    for (unsigned long i = 0; i + 1 < cap; i++) {
        dst[i] = in[i];
        if (in[i] == 0) {
            return 0;
        }
    }
    dst[cap - 1] = 0;
    return OA_POSIX_ENAMETOOLONG;
}

static oa_status_t mono_posix_mem_alloc(void *ctx, oa_u64_t size,
                                        oa_u64_t align, oa_u32_t flags,
                                        void **out) {
    (void)ctx;
    (void)align;
    unsigned long page = pmm_page_size();
    if (page == 0) {
        page = OA_POSIX_PAGE_SIZE;
    }
    if (!out || size == 0 || size > page) {
        return OA_EINVAL;
    }
    void *ptr = pmm_alloc();
    if (!ptr) {
        return OA_ENOMEM;
    }
    if (flags & OA_ALLOC_ZERO) {
        memset(ptr, 0, page);
    }
    *out = ptr;
    return OA_OK;
}

static void mono_posix_mem_free(void *ctx, void *ptr) {
    (void)ctx;
    if (ptr) {
        pmm_free(ptr);
    }
}

static const oa_mem_ops_t g_mono_posix_mem_ops = {
    .size = sizeof(oa_mem_ops_t),
    .alloc = mono_posix_mem_alloc,
    .free = mono_posix_mem_free,
};

static oa_status_t mono_posix_rt_get_iface(oa_runtime_t *rt, oa_u32_t id,
                                           oa_u32_t index, oa_iface_t *out) {
    (void)rt;
    if (!out || id != OA_IFACE_MEM || index != 0) {
        return OA_ENOENT;
    }
    memset(out, 0, sizeof(*out));
    out->id = OA_IFACE_MEM;
    out->ops = &g_mono_posix_mem_ops;
    out->ctx = 0;
    return OA_OK;
}

static const oa_runtime_ops_t g_mono_posix_rt_ops = {
    .size = sizeof(oa_runtime_ops_t),
    .abi_version = 1,
    .get_iface = mono_posix_rt_get_iface,
    .count_iface = 0,
};

static oa_runtime_t g_mono_posix_runtime = {
    .ops = &g_mono_posix_rt_ops,
    .ctx = 0,
    .ifaces = 0,
};

/* VFS core resolves its node/fd-table allocator from runtime.v1's memory
 * iface.  monolithic kernel-pro does not instantiate runtime-kernel (it
 * depends on the legacy process.v1), so the POSIX personality supplies a
 * minimal pmm-backed runtime default for the linked VFS core. */
oa_runtime_t *runtime_default(void) {
    return &g_mono_posix_runtime;
}

static int mono_posix_align_len(long len, unsigned long *out) {
    if (len <= 0) {
        return OA_POSIX_EINVAL;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_USER_MMAP_SIZE) {
        return OA_POSIX_ENOMEM;
    }
    if (size > ~0UL - (OA_POSIX_PAGE_SIZE - 1UL)) {
        return OA_POSIX_ENOMEM;
    }
    size = (size + OA_POSIX_PAGE_SIZE - 1UL) & ~(OA_POSIX_PAGE_SIZE - 1UL);
    if (size > OA_USER_MMAP_SIZE) {
        return OA_POSIX_ENOMEM;
    }
    *out = size;
    return 0;
}

static int mono_posix_check_prot(long raw, int default_rw,
                                 unsigned long *out) {
    unsigned long prot = (unsigned long)raw;
    if (default_rw && prot == 0) {
        prot = OA_PROT_READ | OA_PROT_WRITE;
    }
    if (prot & ~(OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC)) {
        return OA_POSIX_EINVAL;
    }
    if (!(prot & OA_PROT_READ)) {
        return OA_POSIX_EACCES;
    }
    if ((prot & (OA_PROT_WRITE | OA_PROT_EXEC)) ==
        (OA_PROT_WRITE | OA_PROT_EXEC)) {
        return OA_POSIX_EACCES;
    }
    *out = prot;
    return 0;
}

static long mono_posix_mmap(long addr, long len, long prot_arg, long flags,
                            long fd, long off) {
    (void)addr;
    (void)flags;
    (void)off;
    if (fd >= 0) {
        return OA_POSIX_ENOTSUP;
    }
    unsigned long size = 0;
    int rc = mono_posix_align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    unsigned long prot = 0;
    rc = mono_posix_check_prot(prot_arg, 1, &prot);
    if (rc != 0) {
        return rc;
    }
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_POSIX_EINVAL;
    }
    unsigned long pages = size / OA_POSIX_PAGE_SIZE;
    unsigned long va = aspace_mmap_alloc(space, pages);
    if (!va) {
        return OA_POSIX_ENOMEM;
    }
    int arc = aspace_mmap_private(space, va, size);
    if (arc != 0) {
        (void)aspace_unmap(space, va, size);
        return (long)arc;
    }
    if (prot != (OA_PROT_READ | OA_PROT_WRITE)) {
        arc = aspace_protect(space, va, size, prot);
        if (arc != 0) {
            (void)aspace_unmap(space, va, size);
            return (long)arc;
        }
    }
    return (long)va;
}

static long mono_posix_munmap(long addr, long len, long a2,
                              long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || (((unsigned long)addr) & (OA_POSIX_PAGE_SIZE - 1UL))) {
        return OA_POSIX_EINVAL;
    }
    unsigned long size = 0;
    int rc = mono_posix_align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_POSIX_EINVAL;
    }
    return (long)aspace_unmap(space, (unsigned long)addr, size);
}

static long mono_posix_mprotect(long addr, long len, long prot_arg,
                                long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || (((unsigned long)addr) & (OA_POSIX_PAGE_SIZE - 1UL))) {
        return OA_POSIX_EINVAL;
    }
    unsigned long size = 0;
    int rc = mono_posix_align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    unsigned long prot = 0;
    rc = mono_posix_check_prot(prot_arg, 0, &prot);
    if (rc != 0) {
        return rc;
    }
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_POSIX_EINVAL;
    }
    return (long)aspace_protect(space, (unsigned long)addr, size, prot);
}

static long mono_posix_brk(long addr, long a1, long a2,
                           long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    oa_aspace_t space = aspace_current();
    if (!space) {
        return OA_POSIX_EINVAL;
    }
    mono_posix_brk_t *slot = 0;
    for (int i = 0; i < OA_POSIX_BRK_SLOTS; i++) {
        if (g_brk_slots[i].space == space) {
            slot = &g_brk_slots[i];
            break;
        }
        if (!g_brk_slots[i].space && !slot) {
            slot = &g_brk_slots[i];
        }
    }
    if (!slot) {
        return OA_POSIX_EAGAIN;
    }
    if (!slot->space) {
        unsigned long bytes = OA_POSIX_BRK_BYTES;
        if (bytes > OA_USER_MMAP_SIZE) {
            bytes = OA_USER_MMAP_SIZE;
        }
        bytes &= ~(OA_POSIX_PAGE_SIZE - 1UL);
        if (bytes == 0) {
            return OA_POSIX_ENOMEM;
        }
        unsigned long pages = bytes / OA_POSIX_PAGE_SIZE;
        unsigned long va = aspace_mmap_alloc(space, pages);
        if (!va) {
            return OA_POSIX_ENOMEM;
        }
        int rc = aspace_mmap_private(space, va, bytes);
        if (rc != 0) {
            (void)aspace_unmap(space, va, bytes);
            return (long)rc;
        }
        slot->space = space;
        slot->base = va;
        slot->current = va;
        slot->limit = va + bytes;
    }
    if (addr == 0) {
        return (long)slot->current;
    }
    unsigned long target = (unsigned long)addr;
    if (target < slot->base || target > slot->limit) {
        return (long)slot->current;
    }
    slot->current = target;
    return (long)slot->current;
}

static int mono_posix_pid(void) {
    return (int)process_mt_current();
}

static long mono_posix_open(long path, long flags, long mode,
                            long a3, long a4, long a5) {
    (void)mode;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_open(pid, kpath, (int)flags);
}

static long mono_posix_console_read(long buf, long len) {
    if (len <= 0) {
        return 0;
    }
    char kbuf[128];
    unsigned long want = (unsigned long)len;
    if (want > sizeof(kbuf)) {
        want = sizeof(kbuf);
    }
    unsigned long got = 0;
    while (got < want) {
        int c = serial_getc();
        if (c < 0) {
            break;
        }
        kbuf[got++] = (char)c;
        if (c == '\n') {
            break;
        }
    }
    if (got == 0) {
        return OA_POSIX_EAGAIN;
    }
    int rc = mono_posix_copy_out(buf, kbuf, got);
    return rc != 0 ? rc : (long)got;
}

static long mono_posix_read(long fd, long buf, long len,
                            long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len < 0) {
        return OA_POSIX_EINVAL;
    }
    if (len == 0) {
        return 0;
    }
    if (fd == 0) {
        return mono_posix_console_read(buf, len);
    }
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kbuf[128];
    long total = 0;
    while (total < len) {
        unsigned long want = (unsigned long)(len - total);
        if (want > sizeof(kbuf)) {
            want = sizeof(kbuf);
        }
        long n = vfs_read(pid, (int)fd, kbuf, want);
        if (n < 0) {
            return total > 0 ? total : n;
        }
        if (n == 0) {
            break;
        }
        int rc = mono_posix_copy_out(buf + total, kbuf, (unsigned long)n);
        if (rc != 0) {
            return total > 0 ? total : rc;
        }
        total += n;
        if ((unsigned long)n < want) {
            break;
        }
    }
    return total;
}

static long mono_posix_write(long fd, long buf, long len,
                             long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len < 0) {
        return OA_POSIX_EINVAL;
    }
    if (len == 0) {
        return 0;
    }
    if (!buf) {
        return OA_POSIX_EFAULT;
    }
    if (fd == 1 || fd == 2) {
        char kbuf[128];
        long done = 0;
        while (done < len) {
            unsigned long chunk = (unsigned long)(len - done);
            if (chunk > sizeof(kbuf)) {
                chunk = sizeof(kbuf);
            }
            int rc = mono_posix_copy_in(kbuf, buf + done, chunk);
            if (rc != 0) {
                return rc;
            }
            serial_write(kbuf, chunk);
            done += (long)chunk;
        }
        return len;
    }
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kbuf[128];
    long total = 0;
    while (total < len) {
        unsigned long chunk = (unsigned long)(len - total);
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }
        int rc = mono_posix_copy_in(kbuf, buf + total, chunk);
        if (rc != 0) {
            return total > 0 ? total : rc;
        }
        long n = vfs_write(pid, (int)fd, kbuf, chunk);
        if (n < 0) {
            return total > 0 ? total : n;
        }
        total += n;
        if ((unsigned long)n < chunk) {
            break;
        }
    }
    return total;
}

static long mono_posix_close(long fd, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd >= 0 && fd <= 2) {
        return 0;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_close(pid, (int)fd);
}

static long mono_posix_lseek(long fd, long offset, long whence,
                             long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return (-29);
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_seek(pid, (int)fd, offset, (int)whence);
}

static long mono_posix_stat(long path, long out, long a2,
                            long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_vfs_stat_t st;
    rc = vfs_stat(pid, kpath, &st);
    if (rc < 0) {
        return rc;
    }
    rc = mono_posix_copy_out(out, &st, sizeof(st));
    return rc != 0 ? rc : 0;
}

static long mono_posix_fstat(long fd, long out, long a2,
                             long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_vfs_stat_t st;
    int rc = vfs_fstat(pid, (int)fd, &st);
    if (rc < 0) {
        return rc;
    }
    rc = mono_posix_copy_out(out, &st, sizeof(st));
    return rc != 0 ? rc : 0;
}

static long mono_posix_mkdir(long path, long mode, long a2,
                             long a3, long a4, long a5) {
    (void)mode;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_mkdir(pid, kpath);
}

static long mono_posix_unlink(long path, long a1, long a2,
                              long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_unlink(pid, kpath);
}

static long mono_posix_rmdir(long path, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_rmdir(pid, kpath);
}

static long mono_posix_getdents(long fd, long buf, long len,
                                long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3 || len <= 0) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    unsigned long entry = sizeof(oa_vfs_dirent_t);
    unsigned long total = 0;
    while (total + entry <= (unsigned long)len) {
        oa_vfs_dirent_t de;
        long rc = vfs_readdir(pid, (int)fd, &de);
        if (rc < 0) {
            return total > 0 ? (long)total : rc;
        }
        if (rc == 0) {
            break;
        }
        int crc = mono_posix_copy_out(buf + (long)total, &de, entry);
        if (crc != 0) {
            return total > 0 ? (long)total : crc;
        }
        total += entry;
    }
    return (long)total;
}

static long mono_posix_chdir(long path, long a1, long a2,
                             long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_chdir(pid, kpath);
}

static long mono_posix_getcwd(long buf, long len, long a2,
                              long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kbuf[OA_VFS_PATH_MAX];
    unsigned long cap = (unsigned long)len;
    if (cap > sizeof(kbuf)) {
        cap = sizeof(kbuf);
    }
    int rc = vfs_getcwd(pid, kbuf, cap);
    if (rc < 0) {
        return rc;
    }
    unsigned long n = 0;
    while (kbuf[n]) {
        n++;
    }
    rc = mono_posix_copy_out(buf, kbuf, n + 1);
    return rc != 0 ? rc : 0;
}

static long mono_posix_ftruncate(long fd, long len, long a2,
                                 long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3 || len < 0) {
        return fd < 3 ? OA_POSIX_EBADF : OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_ftruncate(pid, (int)fd, (unsigned long)len);
}

static long mono_posix_rename(long oldpath, long newpath, long a2,
                              long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char oldbuf[OA_POSIX_PATH_MAX];
    char newbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(oldbuf, sizeof(oldbuf), oldpath);
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_copy_path(newbuf, sizeof(newbuf), newpath);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_rename(pid, oldbuf, newbuf);
}

static long mono_posix_fork(long a0, long a1, long a2, long a3,
                            long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_aspace_t old = (oa_aspace_t)process_mt_aspace(pid);
    if (!old) {
        return OA_POSIX_EINVAL;
    }
    oa_aspace_t space = aspace_clone(old);
    if (!space) {
        return OA_POSIX_ENOMEM;
    }
    process_mt_pid_t child = process_mt_fork(pid, space);
    if (child <= 0) {
        (void)aspace_destroy(space);
        return child;
    }
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        (void)vfs_dup(pid, child, fd);
    }
    (void)vfs_copy_cwd(pid, child);
    (void)process_mt_set_result(child, 0);
    return (long)child;
}

static long mono_posix_kill(long pid, long sig, long a2, long a3,
                            long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (pid <= 0 || sig < 0 || sig > 31) {
        return OA_POSIX_EINVAL;
    }
    if (sig == 0) {
        process_mt_info_t info;
        return process_mt_info((process_mt_pid_t)pid, &info) == 0 ? 0
                                                                   : -3;
    }
    process_mt_info_t info;
    if (process_mt_info((process_mt_pid_t)pid, &info) != 0) {
        return -3;
    }
    if (sig == 9 || sig == 15 || sig == 2 || sig == 6) {
        (void)vfs_process_cleanup((int)pid);
        (void)process_mt_exit((process_mt_pid_t)pid, -(int)sig);
        return 0;
    }
    return 0;
}

static long mono_posix_wait_pid(long pid, long status, long nohang,
                                long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int code = 0;
    process_mt_pid_t child =
        process_mt_try_wait((process_mt_pid_t)pid, &code);
    if (child < 0) {
        return (long)child;
    }
    if (status) {
        int rc = mono_posix_copy_out(status, &code, sizeof(code));
        if (rc != 0) {
            return rc;
        }
    }
    return (long)child;
}

static long mono_posix_symlink(long target, long linkpath, long a2,
                               long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char tbuf[OA_POSIX_PATH_MAX];
    char lbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(tbuf, sizeof(tbuf), target);
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_copy_path(lbuf, sizeof(lbuf), linkpath);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    return pid > 0 ? vfs_symlink(pid, tbuf, lbuf) : OA_POSIX_EINVAL;
}

static long mono_posix_link(long oldpath, long newpath, long a2,
                            long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char oldbuf[OA_POSIX_PATH_MAX];
    char newbuf[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(oldbuf, sizeof(oldbuf), oldpath);
    if (rc != 0) {
        return rc;
    }
    rc = mono_posix_copy_path(newbuf, sizeof(newbuf), newpath);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    return pid > 0 ? vfs_link(pid, oldbuf, newbuf) : OA_POSIX_EINVAL;
}

static long mono_posix_readlink(long path, long buf, long len, long a3,
                                long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return OA_POSIX_EINVAL;
    }
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    char target[OA_VFS_PATH_MAX];
    unsigned long cap = (unsigned long)len;
    if (cap > sizeof(target)) {
        cap = sizeof(target);
    }
    long n = vfs_readlink(pid, kpath, target, cap);
    if (n < 0) {
        return n;
    }
    rc = mono_posix_copy_out(buf, target, (unsigned long)n);
    return rc != 0 ? rc : n;
}

static long mono_posix_lstat(long path, long out, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    oa_vfs_stat_t st;
    rc = vfs_lstat(pid, kpath, &st);
    if (rc < 0) {
        return rc;
    }
    rc = mono_posix_copy_out(out, &st, sizeof(st));
    return rc != 0 ? rc : 0;
}

static long mono_posix_fsync(long fd, long a1, long a2, long a3,
                             long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EINVAL;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_fsync(pid, (int)fd);
}

static long mono_posix_chmod(long path, long mode, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_chmod(pid, kpath, (unsigned int)mode);
}

static long mono_posix_fchmod(long fd, long mode, long a2, long a3,
                              long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_fchmod(pid, (int)fd, (unsigned int)mode);
}

static long mono_posix_chown(long path, long uid, long gid,
                             long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_chown(pid, kpath, (int)uid, (int)gid);
}

static long mono_posix_lchown(long path, long uid, long gid,
                              long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    char kpath[OA_POSIX_PATH_MAX];
    int rc = mono_posix_copy_path(kpath, sizeof(kpath), path);
    if (rc != 0) {
        return rc;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_lchown(pid, kpath, (int)uid, (int)gid);
}

static long mono_posix_fchown(long fd, long uid, long gid,
                              long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_fchown(pid, (int)fd, (int)uid, (int)gid);
}

static long mono_posix_dup(long fd, long a1, long a2,
                           long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (fd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_dup(pid, pid, (int)fd);
}

static long mono_posix_dup2(long oldfd, long newfd, long a2,
                            long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (oldfd < 3 || newfd < 3) {
        return OA_POSIX_EBADF;
    }
    int pid = mono_posix_pid();
    if (pid <= 0) {
        return OA_POSIX_EINVAL;
    }
    return vfs_dup2(pid, (int)oldfd, (int)newfd);
}

int mono_posix_init(void) {
    if (vfs_init() != 0) {
        return OA_POSIX_EINVAL;
    }
    if (mono_syscall_register(OA_MONO_SYS_MMAP, mono_posix_mmap) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MUNMAP, mono_posix_munmap) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MPROTECT,
                              mono_posix_mprotect) != 0 ||
        mono_syscall_register(OA_MONO_SYS_BRK, mono_posix_brk) != 0 ||
        mono_syscall_register(OA_MONO_SYS_WRITE, mono_posix_write) != 0 ||
        mono_syscall_register(OA_MONO_SYS_READ, mono_posix_read) != 0 ||
        mono_syscall_register(OA_MONO_SYS_OPEN, mono_posix_open) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CLOSE, mono_posix_close) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LSEEK, mono_posix_lseek) != 0 ||
        mono_syscall_register(OA_MONO_SYS_STAT, mono_posix_stat) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FSTAT, mono_posix_fstat) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MKDIR, mono_posix_mkdir) != 0 ||
        mono_syscall_register(OA_MONO_SYS_UNLINK, mono_posix_unlink) != 0 ||
        mono_syscall_register(OA_MONO_SYS_RMDIR, mono_posix_rmdir) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETDENTS,
                              mono_posix_getdents) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CHDIR, mono_posix_chdir) != 0 ||
        mono_syscall_register(OA_MONO_SYS_GETCWD, mono_posix_getcwd) != 0 ||
        mono_syscall_register(OA_MONO_SYS_DUP, mono_posix_dup) != 0 ||
        mono_syscall_register(OA_MONO_SYS_DUP2, mono_posix_dup2) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FTRUNCATE,
                              mono_posix_ftruncate) != 0 ||
        mono_syscall_register(OA_MONO_SYS_RENAME, mono_posix_rename) != 0 ||
        mono_syscall_register(OA_MONO_SYS_SYMLINK, mono_posix_symlink) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LINK, mono_posix_link) != 0 ||
        mono_syscall_register(OA_MONO_SYS_READLINK, mono_posix_readlink) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LSTAT, mono_posix_lstat) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CHMOD, mono_posix_chmod) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FCHMOD, mono_posix_fchmod) != 0 ||
        mono_syscall_register(OA_MONO_SYS_CHOWN, mono_posix_chown) != 0 ||
        mono_syscall_register(OA_MONO_SYS_LCHOWN, mono_posix_lchown) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FCHOWN, mono_posix_fchown) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FSYNC, mono_posix_fsync) != 0 ||
        mono_syscall_register(OA_MONO_SYS_FORK, mono_posix_fork) != 0 ||
        mono_syscall_register(OA_MONO_SYS_KILL, mono_posix_kill) != 0 ||
        mono_syscall_register(OA_MONO_SYS_WAIT_PID, mono_posix_wait_pid) != 0) {
        return OA_POSIX_EINVAL;
    }
    return 0;
}
