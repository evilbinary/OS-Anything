/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * musl syscall group: memory mapping, brk, mremap/madvise.
 */

#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "libc.h"
#include "libuser.h"
#include "musl_internal.h"

/* Keep a small static heap for the freestanding allocator backend.  Large
 * runtimes (for example the Rust NSH desktop daemon) may provide a strong
 * oa_musl_heap_region() symbol backed by their own larger BSS arena. */
#define OA_MUSL_HEAP_SIZE (64U * 1024U)
static unsigned char g_musl_heap[OA_MUSL_HEAP_SIZE] __attribute__((aligned(4096)));
static unsigned long g_musl_brk;
static unsigned long g_musl_mmap_next;

__attribute__((__weak__))
unsigned char *oa_musl_heap_region(unsigned long *size) {
    if (size) {
        *size = OA_MUSL_HEAP_SIZE;
    }
    return g_musl_heap;
}

static unsigned long g_heap_base;
static unsigned long g_heap_size;

static void heap_probe(void) {
    if (g_heap_base != 0) {
        return;
    }
    unsigned long size = 0;
    unsigned char *base = oa_musl_heap_region(&size);
    if (!base || size == 0) {
        base = g_musl_heap;
        size = OA_MUSL_HEAP_SIZE;
    }
    g_heap_base = (unsigned long)base;
    g_heap_size = size;
}

static unsigned long heap_start(void) {
    heap_probe();
    return g_heap_base;
}

static unsigned long heap_end(void) {
    heap_probe();
    return g_heap_base + g_heap_size;
}

static long musl_brk(long addr) {
    long rc = oa_brk((unsigned long)addr);
    if (rc >= 0) {
        return rc;
    }
    if (!g_musl_brk) {
        g_musl_brk = heap_start();
    }
    if (addr == 0) {
        return (long)g_musl_brk;
    }
    unsigned long limit = g_musl_mmap_next ? g_musl_mmap_next : heap_end();
    if (addr < (long)heap_start() || addr > (long)limit) {
        return -ENOMEM;
    }
    g_musl_brk = (unsigned long)addr;
    return addr;
}

static void *musl_arena_mmap(void *start, size_t len) {
    if (start) {
        return start;
    }
    if (len == 0) {
        errno = EINVAL;
        return MAP_FAILED;
    }
    unsigned long size = ((unsigned long)len + 4095UL) & ~4095UL;
    if (size < len || size > heap_end() - heap_start()) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    unsigned long top = g_musl_mmap_next ? g_musl_mmap_next : heap_end();
    top &= ~4095UL;
    unsigned long floor = g_musl_brk ? g_musl_brk : heap_start();
    if (top < size || top - size < floor) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    top -= size;
    g_musl_mmap_next = top;
    return (void *)top;
}

static long musl_do_mremap(void *old_address, unsigned long old_size,
                           unsigned long new_size, int flags) {
    if (!old_address || old_size == 0 || new_size == 0) {
        return -EINVAL;
    }
    if (flags & ~MREMAP_MAYMOVE) {
        return -EINVAL;
    }
    unsigned long old_aligned = (old_size + 4095UL) & ~4095UL;
    if (old_aligned < old_size) {
        return -ENOMEM;
    }
    if (new_size <= old_size) {
        unsigned long keep = (new_size + 4095UL) & ~4095UL;
        if (keep < old_aligned) {
            (void)oa_munmap_ex((char *)old_address + keep,
                               old_aligned - keep);
        }
        return (long)old_address;
    }
    if (!(flags & MREMAP_MAYMOVE)) {
        return -ENOMEM;
    }
    unsigned long alloc = (new_size + 4095UL) & ~4095UL;
    if (alloc < new_size) {
        return -ENOMEM;
    }
    long rc = oa_mmap_ex(0, alloc, OA_PROT_READ | OA_PROT_WRITE,
                         0, -1, 0);
    if (rc <= 0) {
        void *fb = musl_arena_mmap(0, alloc);
        if (fb != MAP_FAILED) {
            rc = (long)fb;
        } else {
            return rc < 0 ? rc : -ENOMEM;
        }
    }
    memcpy((void *)rc, old_address, old_size);
    (void)oa_munmap_ex(old_address, old_aligned);
    return rc;
}

void *__mremap(void *old_address, size_t old_size, size_t new_size,
               int flags, ...) {
    long rc = musl_do_mremap(old_address, (unsigned long)old_size,
                             (unsigned long)new_size, flags);
    if (rc < 0) {
        errno = (int)-rc;
        return MAP_FAILED;
    }
    return (void *)rc;
}

int __madvise(void *addr, size_t len, int advice) {
    (void)advice;
    if (!addr || len == 0) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

__attribute__((__weak__)) int madvise(void *addr, size_t len, int advice) {
    return __madvise(addr, len, advice);
}

void __vm_wait(void) {
}

void __vm_lock(void) {
}

void __vm_unlock(void) {
}


long musl_sys_mm(long nr, long a0, long a1, long a2, long a3,
                 long a4, long a5) {
    switch (nr) {
    case SYS_mmap: {
        int fd = (int)a4;
        int flags = (int)a3;
        int prot = (int)a2;
        if (!(flags & MAP_ANONYMOUS)) {
            if (fd < 0) {
                return -EBADF;
            }
            oa_stat_t fst;
            if (oa_fstat(fd, &fst) == 0 && fst.type != 1) {
                return -ENODEV;
            }
            int oflags = 0;
            int frc = musl_fd_open_flags(fd, &oflags);
            if (frc < 0) {
                return frc;
            }
            int acc = oflags & O_ACCMODE;
            if ((prot & PROT_READ) && acc == O_WRONLY) {
                return -EACCES;
            }
            if ((prot & PROT_WRITE) && (flags & MAP_SHARED) &&
                acc == O_RDONLY) {
                return -EACCES;
            }
            if (__oa_musl_mlock_future() && __oa_musl_euid() != 0) {
                unsigned long long lim = __oa_musl_memlock_cur();
                if (lim != ~0ULL && (unsigned long long)a1 > lim) {
                    return -EAGAIN;
                }
            }
        }
        long rc = oa_mmap_ex((void *)(unsigned long)a0,
                             (unsigned long)a1, prot, flags, fd, (long)a5);
        if ((rc == -ENOMEM || rc == -ENOSYS || rc == -ENOTSUP) &&
            a0 == 0 && fd < 0 && a5 == 0 &&
            (flags & MAP_FIXED) == 0) {
            void *fb = musl_arena_mmap(0, (size_t)a1);
            if (fb != MAP_FAILED) {
                return (long)fb;
            }
            return -ENOMEM;
        }
        return rc;
    }
    case SYS_munmap:
        return oa_munmap_ex((void *)(unsigned long)a0,
                            (unsigned long)a1);
    case SYS_mprotect:
        return oa_mprotect_ex((void *)(unsigned long)a0,
                              (unsigned long)a1, (int)a2);
    case SYS_msync:
        if (__oa_musl_mlock_active() && ((int)a2 & MS_INVALIDATE)) {
            return -EBUSY;
        }
        return oa_msync_ex((void *)(unsigned long)a0,
                           (unsigned long)a1, (int)a2);
    case SYS_mremap:
        return musl_do_mremap((void *)(unsigned long)a0,
                              (unsigned long)a1, (unsigned long)a2,
                              (int)a3);
    case SYS_madvise:
        if (!a0 || a1 == 0) {
            return -EINVAL;
        }
        return 0;
    case SYS_brk:
        return musl_brk(a0);
    default:
        return OA_MUSL_SYSCALL_UNHANDLED;
    }
}
