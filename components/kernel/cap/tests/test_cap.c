/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Host unit tests for the unified kernel cap table.
 */

#include <stdio.h>

#include "cap.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void) {
    cap_table_init();
    unsigned int rights = 0;

    int base = cap_grant_base(10, OA_CAP_OBJ_ENDPOINT, 4, 0xFFFFFFFFu);
    CHECK(base > 0);
    CHECK(cap_lookup_root(10, OA_CAP_OBJ_ENDPOINT, 4, &rights) == 0);
    CHECK(rights == 0xFFFFFFFFu);
    CHECK(cap_lookup(10, OA_CAP_OBJ_ENDPOINT, 4, (unsigned int)base,
                      &rights) == 0);
    CHECK(cap_has(10, OA_CAP_OBJ_ENDPOINT, 4));

    int child = cap_derive(10, (unsigned int)base, 1U);
    CHECK(child > 0);
    CHECK(cap_lookup(10, OA_CAP_OBJ_ENDPOINT, 4, (unsigned int)child,
                      &rights) == 0);
    CHECK(rights == 1U);
    CHECK(cap_derive(10, (unsigned int)child, 2U) == -1);

    CHECK(cap_revoke_token(10, (unsigned int)child) == 0);
    CHECK(cap_lookup(10, OA_CAP_OBJ_ENDPOINT, 4, (unsigned int)child,
                      &rights) != 0);
    CHECK(cap_lookup_root(10, OA_CAP_OBJ_ENDPOINT, 4, &rights) == 0);

    /* Service grant: token-only cap, not a base endpoint cap. */
    int grant = cap_grant(20, OA_CAP_OBJ_ENDPOINT, 4, 1U, 0);
    CHECK(grant > 0);
    CHECK(cap_lookup(20, OA_CAP_OBJ_ENDPOINT, 4, 0, &rights) != 0);
    CHECK(cap_lookup(20, OA_CAP_OBJ_ENDPOINT, 4, (unsigned int)grant,
                      &rights) == 0);
    CHECK(rights == 1U);

    /* IRQ and SHM use the same tree. */
    int irq = cap_grant_base(20, OA_CAP_OBJ_IRQ, 33, 1U);
    CHECK(irq > 0);
    CHECK(cap_lookup_root(20, OA_CAP_OBJ_IRQ, 33, &rights) == 0);
    int shm = cap_grant_base(20, OA_CAP_OBJ_SHM, 1, 3U);
    CHECK(shm > 0);
    int shm_child = cap_transfer(20, 30, (unsigned int)shm, 1U);
    CHECK(shm_child > 0);
    CHECK(cap_rights_any(30, OA_CAP_OBJ_SHM, 1) == 1U);
    CHECK(cap_lookup(30, OA_CAP_OBJ_SHM, 1, (unsigned int)shm_child,
                      &rights) == 0);

    /* Revoking the owner root cascades to the delegated child. */
    CHECK(cap_revoke_token(20, (unsigned int)shm) == 0);
    CHECK(cap_lookup(30, OA_CAP_OBJ_SHM, 1, (unsigned int)shm_child,
                      &rights) != 0);
    CHECK(cap_rights_any(30, OA_CAP_OBJ_SHM, 1) == 0);

    CHECK(cap_revoke_object(OA_CAP_OBJ_IRQ, 33) == 0);
    CHECK(cap_lookup_root(20, OA_CAP_OBJ_IRQ, 33, &rights) != 0);

    int ntok = cap_grant_base(40, OA_CAP_OBJ_NOTIFY, 1, 3U);
    CHECK(ntok > 0);
    int nchild = cap_transfer(40, 41, (unsigned int)ntok, 1U);
    CHECK(nchild > 0);
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int nrights = 0;
    CHECK(cap_inspect(41, (unsigned int)nchild, &kind, &object,
                      &nrights) == 0);
    CHECK(kind == OA_CAP_OBJ_NOTIFY);
    CHECK(object == 1U);
    CHECK(nrights == 1U);
    CHECK(cap_inspect(41, (unsigned int)nchild, 0, 0, 0) == 0);
    CHECK(cap_transfer(41, 42, (unsigned int)nchild, 1U) == -1);
    CHECK(cap_revoke_token(40, (unsigned int)ntok) == 0);
    CHECK(cap_inspect(41, (unsigned int)nchild, &kind, &object,
                      &nrights) != 0);

    CHECK(cap_release(10) == 0);
    CHECK(cap_lookup_root(10, OA_CAP_OBJ_ENDPOINT, 4, &rights) != 0);
    CHECK(cap_release(20) == 0);
    CHECK(cap_lookup(20, OA_CAP_OBJ_ENDPOINT, 4, (unsigned int)grant,
                      &rights) != 0);

    if (failures) {
        return 1;
    }
    printf("cap: all tests passed\n");
    return 0;
}
