/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Small helpers shared by EL0 IPC service cores: reply encoding that matches
 * generated IPC clients and task-liveness checks for SHM session reaping.
 */

#ifndef OA_IPC_SERVICE_UTIL_H
#define OA_IPC_SERVICE_UTIL_H

#include "runtime.h"

static inline void ipc_service_reply_rc(oa_ipc_msg_t *msg, int rc) {
    if (!msg) {
        return;
    }
    if (rc < 0) {
        msg->code = (long)rc;
        return;
    }
    msg->code = 0;
    msg->words[0] = (unsigned long)rc;
}

static inline int ipc_service_task_field(const char *line, long len,
                                         int index, char *out,
                                         unsigned long max) {
    long p = 0;
    for (int i = 0; i < index; i++) {
        while (p < len && line[p] == ' ') {
            p++;
        }
        while (p < len && line[p] != ' ') {
            p++;
        }
    }
    while (p < len && line[p] == ' ') {
        p++;
    }
    long start = p;
    while (p < len && line[p] != ' ') {
        p++;
    }
    long n = p - start;
    if (n <= 0 || max == 0) {
        return -1;
    }
    unsigned long w = 0;
    while (w < (unsigned long)n && w + 1 < max) {
        out[w] = line[start + w];
        w++;
    }
    out[w] = 0;
    return 0;
}

static inline int ipc_service_task_alive(long pid) {
    char buf[2048];
    long n = rt_task_info(buf, sizeof(buf));
    if (n <= 0) {
        return 0;
    }
    if (n > (long)sizeof(buf)) {
        n = (long)sizeof(buf);
    }
    for (long i = 0; i < n;) {
        long start = i;
        while (i < n && buf[i] != '\n') {
            i++;
        }
        long end = i;
        if (i < n) {
            i++;
        }
        if (end <= start || buf[start] < '0' || buf[start] > '9') {
            continue;
        }
        long p = start;
        long value = 0;
        while (p < end && buf[p] >= '0' && buf[p] <= '9') {
            value = value * 10 + (buf[p] - '0');
            p++;
        }
        if (value != pid) {
            continue;
        }
        char state[12];
        if (ipc_service_task_field(buf + start, end - start, 3, state,
                                   sizeof(state)) != 0) {
            return 0;
        }
        return !(state[0] == 'd' && state[1] == 'e' && state[2] == 'a' &&
                 state[3] == 'd' && state[4] == 0);
    }
    return 0;
}

#endif /* OA_IPC_SERVICE_UTIL_H */
