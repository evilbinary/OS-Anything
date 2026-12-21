/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Monolithic POSIX personality.  Registers anonymous memory-management
 * handlers on mono.syscall.v1 using the per-process aspace mmap region.
 */

#include "mono_posix.h"
#include "mono_syscall.h"
#include "aspace.h"

#define OA_POSIX_EACCES (-13)
#define OA_POSIX_EINVAL (-22)
#define OA_POSIX_ENOMEM (-12)
#define OA_POSIX_ENOTSUP (-95)

#define OA_POSIX_PAGE_SIZE 4096UL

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

int mono_posix_init(void) {
    if (mono_syscall_register(OA_MONO_SYS_MMAP, mono_posix_mmap) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MUNMAP, mono_posix_munmap) != 0 ||
        mono_syscall_register(OA_MONO_SYS_MPROTECT,
                              mono_posix_mprotect) != 0) {
        return OA_POSIX_EINVAL;
    }
    return 0;
}
