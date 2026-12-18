/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-15
 *
 * Host unit tests for notification objects and wake modes.
 */

#include <stdio.h>

#include "notify.h"
#include "cap.h"
#include "process.h"

static int failures;
static unsigned long g_frames[8];
static int g_blocked[8];

int process_set_result(oa_pid_t pid, unsigned long value) {
    if (pid <= 0 || pid >= 8) {
        return -22;
    }
    g_frames[pid] = value;
    return 0;
}

int process_is_blocked(oa_pid_t pid) {
    return pid > 0 && pid < 8 ? g_blocked[pid] : 0;
}

int process_wake(oa_pid_t pid) {
    if (pid <= 0 || pid >= 8) {
        return -22;
    }
    g_blocked[pid] = 0;
    return 0;
}

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

int main(void) {
    cap_table_init();
    notify_init();
    notify_set_wake_hook(0);

    int id = notify_create(1, OA_NOTIFY_RIGHTS);
    CHECK(id == 1);
    unsigned int base = cap_root_token(1, OA_CAP_OBJ_NOTIFY, (unsigned)id);
    CHECK(base > 0);
    int w2 = cap_transfer(1, 2, base, OA_NOTIFY_RIGHT_WAIT);
    int w3 = cap_transfer(1, 3, base, OA_NOTIFY_RIGHT_WAIT);
    CHECK(w2 > 0);
    CHECK(w3 > 0);

    /* Non-blocking try_wait. */
    CHECK(notify_wait_try(1, id, 1UL) == -11);
    CHECK(notify_signal(1, id, 1UL) == 0);
    CHECK(notify_wait_try(1, id, 1UL) == 1L);
    CHECK(notify_wait_try(1, id, 1UL) == -11);

    /* WAKE_ONE: one waiter per signal. */
    g_blocked[2] = 1;
    g_blocked[3] = 1;
    g_frames[2] = 0;
    g_frames[3] = 0;
    CHECK(notify_wait_register(2, id, 1UL) == 0);
    CHECK(notify_wait_register(3, id, 1UL) == 0);
    CHECK(notify_signal_mode(1, id, 1UL, OA_NOTIFY_SIGNAL_WAKE_ONE) == 0);
    CHECK((g_blocked[2] == 0) + (g_blocked[3] == 0) == 1);
    CHECK((g_blocked[2] == 0 ? g_frames[2] : g_frames[3]) == 1UL);
    CHECK(notify_signal_mode(1, id, 1UL, OA_NOTIFY_SIGNAL_WAKE_ONE) == 0);
    CHECK(g_blocked[2] == 0 && g_blocked[3] == 0);

    /* WAKE_ALL: all matching waiters wake and signaled bits are consumed. */
    g_blocked[2] = 1;
    g_blocked[3] = 1;
    g_frames[2] = 0;
    g_frames[3] = 0;
    CHECK(notify_wait_register(2, id, 1UL) == 0);
    CHECK(notify_wait_register(3, id, 2UL) == 0);
    CHECK(notify_signal_mode(1, id, 3UL, OA_NOTIFY_SIGNAL_WAKE_ALL) == 0);
    CHECK(g_frames[2] == 1UL);
    CHECK(g_frames[3] == 2UL);
    CHECK(g_blocked[2] == 0 && g_blocked[3] == 0);
    CHECK(notify_wait_try(1, id, 3UL) == -11);

    CHECK(notify_destroy(1, id) == 0);
    CHECK(notify_wait_try(1, id, 1UL) == -22);

    if (failures) {
        return 1;
    }
    printf("notify: all tests passed\n");
    return 0;
}
