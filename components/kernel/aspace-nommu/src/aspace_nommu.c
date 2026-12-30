/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * Single address space backend for MMU-less ESP32-C3 processes.
 */

#include "aspace.h"

static int g_space_token;

oa_aspace_t aspace_create(void) {
    return &g_space_token;
}

oa_aspace_t aspace_clone(oa_aspace_t space) {
    return space ? space : &g_space_token;
}

int aspace_handle_fault(oa_aspace_t space, unsigned long va) {
    (void)space;
    (void)va;
    return -22;
}

int aspace_protect_code(oa_aspace_t space) {
    (void)space;
    return 0;
}

int aspace_protect(oa_aspace_t space, unsigned long va, unsigned long size,
                   unsigned long prot) {
    (void)space;
    (void)va;
    (void)size;
    (void)prot;
    return 0;
}

int aspace_mmap_private(oa_aspace_t space, unsigned long va,
                        unsigned long size) {
    (void)space;
    (void)va;
    (void)size;
    return 0;
}

int aspace_map_page(oa_aspace_t space, unsigned long va,
                    unsigned long pa, unsigned long prot, int shared) {
    (void)space;
    (void)va;
    (void)pa;
    (void)prot;
    (void)shared;
    return 0;
}

unsigned long aspace_mmap_alloc(oa_aspace_t space, unsigned long pages) {
    (void)space;
    (void)pages;
    return 0;
}

int aspace_map(oa_aspace_t space, unsigned long va, unsigned long pa,
               unsigned long size, unsigned long flags) {
    (void)space;
    (void)va;
    (void)pa;
    (void)size;
    (void)flags;
    return 0;
}

int aspace_map_shared(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size, unsigned long prot) {
    (void)space;
    (void)va;
    (void)pa;
    (void)size;
    (void)prot;
    return 0;
}

int aspace_map_device(oa_aspace_t space, unsigned long va, unsigned long pa,
                      unsigned long size) {
    (void)space;
    (void)va;
    (void)pa;
    (void)size;
    return 0;
}

unsigned long aspace_map_phys(oa_aspace_t space, unsigned long pa,
                              unsigned long size, oa_aspace_map_type_t type) {
    (void)space;
    (void)size;
    (void)type;
    return pa;
}

int aspace_unmap_phys(oa_aspace_t space, unsigned long va, unsigned long size) {
    (void)space;
    (void)va;
    (void)size;
    return 0;
}

int aspace_unmap(oa_aspace_t space, unsigned long va, unsigned long size) {
    (void)space;
    (void)va;
    (void)size;
    return 0;
}

int aspace_unmap_page(oa_aspace_t space, unsigned long va) {
    (void)space;
    (void)va;
    return 0;
}

unsigned long aspace_translate(oa_aspace_t space, unsigned long va) {
    (void)space;
    return va;
}

unsigned long aspace_memory_bytes(oa_aspace_t space) {
    (void)space;
    return 0;
}

int aspace_switch(oa_aspace_t space) {
    (void)space;
    return 0;
}

int aspace_destroy(oa_aspace_t space) {
    (void)space;
    return 0;
}

oa_aspace_t aspace_current(void) {
    return &g_space_token;
}

void aspace_set_fill(oa_aspace_fill_t fn) {
    (void)fn;
}

void aspace_set_tlb_hook(oa_aspace_tlb_hook_t fn) {
    (void)fn;
}
