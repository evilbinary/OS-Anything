/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Host tests for vm.paging.v1 clean-page eviction.
 */

#include <stdio.h>

#include "vm.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static int fault(unsigned long owner, unsigned long vaddr, int write, int now) {
    oa_fault_t f = {owner, vaddr, write, now};
    return vm_handle_page_fault(&f);
}

static void test_clean_eviction(void) {
    vm_init(2);
    vm_set_eviction(1);
    CHECK(fault(1, 0x1000, 0, 1) == 0);
    CHECK(fault(1, 0x2000, 0, 2) == 1);
    vm_on_access(1, 0x1000, 3);

    CHECK(fault(1, 0x3000, 0, 4) == 1);
    unsigned long owner = 0;
    unsigned long vaddr = 0;
    CHECK(vm_take_evicted(&owner, &vaddr) == 1);
    CHECK(owner == 1);
    CHECK(vaddr == 0x2000);
    CHECK(vm_take_evicted(&owner, &vaddr) == 0);
}

static void test_dirty_not_evicted(void) {
    vm_init(2);
    vm_set_eviction(1);
    CHECK(fault(1, 0x1000, 1, 1) >= 0);
    CHECK(fault(1, 0x2000, 1, 2) >= 0);
    CHECK(fault(1, 0x3000, 0, 3) == -1);
    unsigned long owner = 0;
    unsigned long vaddr = 0;
    CHECK(vm_take_evicted(&owner, &vaddr) == 0);
}

static void test_eviction_disabled(void) {
    vm_init(1);
    vm_set_eviction(0);
    CHECK(fault(1, 0x1000, 0, 1) == 0);
    CHECK(fault(1, 0x2000, 0, 2) == -1);
    vm_set_eviction(1);
    CHECK(fault(1, 0x2000, 0, 2) == 0);
    unsigned long owner = 0;
    unsigned long vaddr = 0;
    CHECK(vm_take_evicted(&owner, &vaddr) == 1);
    CHECK(vaddr == 0x1000);
}

static void test_release_frame(void) {
    vm_init(1);
    vm_set_eviction(0);
    CHECK(fault(1, 0x1000, 0, 1) == 0);
    vm_release_frame(0);
    CHECK(fault(1, 0x2000, 0, 2) == 0);
}

int main(void) {
    test_clean_eviction();
    test_dirty_not_evicted();
    test_eviction_disabled();
    test_release_frame();

    if (failures) {
        printf("paging vm tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("paging vm tests: ok\n");
    return 0;
}
