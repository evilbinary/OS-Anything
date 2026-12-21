/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Host unit tests for the monolithic POSIX memory handlers.
 */

#include <stdio.h>

#include "mono_posix.h"
#include "mono_syscall.h"
#include "aspace.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static mono_syscall_fn g_handlers[OA_MONO_SYSCALL_MAX];

int mono_syscall_register(unsigned int nr, mono_syscall_fn fn) {
    if (nr >= OA_MONO_SYSCALL_MAX || !fn) {
        return -22;
    }
    g_handlers[nr] = fn;
    return 0;
}

static long dispatch(unsigned int nr, long a0, long a1, long a2,
                     long a3, long a4, long a5) {
    if (nr >= OA_MONO_SYSCALL_MAX || !g_handlers[nr]) {
        return -38;
    }
    return g_handlers[nr](a0, a1, a2, a3, a4, a5);
}

/* ---- aspace.v1 stubs ---------------------------------------------------- */
static int g_space_token;
static int g_space_valid = 1;
static unsigned long g_mmap_va = 0x48600000UL;
static unsigned long g_alloc_pages;
static int g_alloc_calls;
static int g_private_rc;
static unsigned long g_private_size;
static int g_private_calls;
static int g_protect_rc;
static unsigned long g_protect_size;
static unsigned long g_protect_prot;
static int g_protect_calls;
static int g_unmap_rc;
static unsigned long g_unmap_va;
static unsigned long g_unmap_size;
static int g_unmap_calls;

oa_aspace_t aspace_current(void) {
    return g_space_valid ? &g_space_token : 0;
}

unsigned long aspace_mmap_alloc(oa_aspace_t space, unsigned long pages) {
    if (space != &g_space_token) {
        return 0;
    }
    g_alloc_calls++;
    g_alloc_pages = pages;
    return g_mmap_va;
}

int aspace_mmap_private(oa_aspace_t space, unsigned long va,
                        unsigned long size) {
    (void)space;
    (void)va;
    g_private_calls++;
    g_private_size = size;
    return g_private_rc;
}

int aspace_protect(oa_aspace_t space, unsigned long va, unsigned long size,
                   unsigned long prot) {
    (void)space;
    (void)va;
    g_protect_calls++;
    g_protect_size = size;
    g_protect_prot = prot;
    return g_protect_rc;
}

int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size) {
    (void)space;
    g_unmap_calls++;
    g_unmap_va = va;
    g_unmap_size = size;
    return g_unmap_rc;
}

static void reset_stubs(void) {
    g_space_valid = 1;
    g_mmap_va = 0x48600000UL;
    g_alloc_pages = 0;
    g_alloc_calls = 0;
    g_private_rc = 0;
    g_private_size = 0;
    g_private_calls = 0;
    g_protect_rc = 0;
    g_protect_size = 0;
    g_protect_prot = 0;
    g_protect_calls = 0;
    g_unmap_rc = 0;
    g_unmap_va = 0;
    g_unmap_size = 0;
    g_unmap_calls = 0;
}

int main(void) {
    CHECK(mono_posix_init() == 0);
    CHECK(g_handlers[OA_MONO_SYS_MMAP] != 0);
    CHECK(g_handlers[OA_MONO_SYS_MUNMAP] != 0);
    CHECK(g_handlers[OA_MONO_SYS_MPROTECT] != 0);
    CHECK(dispatch(99, 0, 0, 0, 0, 0, 0) == -38);

    /* Anonymous RW mmap allocates pages and backs them demand-paged. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 8192, 0, 0, -1, 0) ==
          (long)g_mmap_va);
    CHECK(g_alloc_calls == 1);
    CHECK(g_alloc_pages == 2);
    CHECK(g_private_calls == 1);
    CHECK(g_private_size == 8192);
    CHECK(g_protect_calls == 0);

    /* Read-only mmap applies protection after reserving the range. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, OA_PROT_READ, 0, -1, 0) ==
          (long)g_mmap_va);
    CHECK(g_protect_calls == 1);
    CHECK(g_protect_size == 4096);
    CHECK(g_protect_prot == OA_PROT_READ);

    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 0, 0, 0, -1, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, -1, 0, 0, -1, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 8192,
                   OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC,
                   0, -1, 0) == -13);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 8192, 0, 0, 3, 0) == -95);
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, (long)OA_USER_MMAP_SIZE + 1,
                   0, 0, -1, 0) == -12);
    g_mmap_va = 0;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, 0, 0, -1, 0) == -12);
    g_space_valid = 0;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, 0, 0, -1, 0) == -22);

    /* Failures roll back a reserved range. */
    reset_stubs();
    g_private_rc = -12;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, 0, 0, -1, 0) == -12);
    CHECK(g_unmap_calls == 1);
    CHECK(g_unmap_size == 4096);
    reset_stubs();
    g_protect_rc = -13;
    CHECK(dispatch(OA_MONO_SYS_MMAP, 0, 4096, OA_PROT_READ, 0, -1, 0) ==
          -13);
    CHECK(g_unmap_calls == 1);
    CHECK(g_unmap_size == 4096);

    /* munmap requires alignment and rounds the length up to pages. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600001, 4096, 0, 0, 0, 0) ==
          -22);
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600000, 0, 0, 0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0, 4096, 0, 0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600000, 4097, 0, 0, 0, 0) == 0);
    CHECK(g_unmap_calls == 1);
    CHECK(g_unmap_va == 0x48600000UL);
    CHECK(g_unmap_size == 8192);
    g_unmap_rc = -13;
    CHECK(dispatch(OA_MONO_SYS_MUNMAP, 0x48600000, 4096, 0, 0, 0, 0) ==
          -13);

    /* mprotect delegates to aspace_protect with optional RWX checks. */
    reset_stubs();
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600001, 4096, OA_PROT_READ,
                   0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 0, OA_PROT_READ,
                   0, 0, 0) == -22);
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4096, 0,
                   0, 0, 0) == -13);
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4096,
                   OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC,
                   0, 0, 0) == -13);
    CHECK(g_protect_calls == 0);
    CHECK(g_handlers[OA_MONO_SYS_BRK] != 0);

    /* brk reserves one mmap-backed heap region per aspace. */
    reset_stubs();
    long heap_base = dispatch(OA_MONO_SYS_BRK, 0, 0, 0, 0, 0, 0);
    CHECK(heap_base == (long)g_mmap_va);
    CHECK(g_alloc_calls == 1);
    CHECK(g_alloc_pages == 256);
    CHECK(g_private_calls == 1);
    CHECK(g_private_size == 1024UL * 1024UL);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base + 4096, 0, 0, 0, 0, 0) ==
          heap_base + 4096);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base, 0, 0, 0, 0, 0) ==
          heap_base);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base + 4096, 0, 0, 0, 0, 0) ==
          heap_base + 4096);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base + 1024L * 1024L + 4096,
                   0, 0, 0, 0, 0) == heap_base + 4096);
    CHECK(dispatch(OA_MONO_SYS_BRK, heap_base - 4096,
                   0, 0, 0, 0, 0) == heap_base + 4096);
    g_space_valid = 0;
    CHECK(dispatch(OA_MONO_SYS_BRK, 0, 0, 0, 0, 0, 0) == -22);
    g_space_valid = 1;

    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4097, OA_PROT_READ,
                   0, 0, 0) == 0);
    CHECK(g_protect_calls == 1);
    CHECK(g_protect_size == 8192);
    CHECK(g_protect_prot == OA_PROT_READ);
    g_protect_rc = -13;
    CHECK(dispatch(OA_MONO_SYS_MPROTECT, 0x48600000, 4096, OA_PROT_READ,
                   0, 0, 0) == -13);

    if (failures) {
        printf("syscall-mono-posix: %d test(s) failed\n", failures);
        return 1;
    }
    printf("syscall-mono-posix: all tests passed\n");
    return 0;
}
