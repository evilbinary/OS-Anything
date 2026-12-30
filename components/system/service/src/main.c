/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Microkernel service process entry.
 *
 * service_init() selects the IPC binding; this file only supplies the
 * microkernel hooks (endpoint ownership and cap grant) and the recv/reply
 * loop.  The registry/cap/dispatcher stay transport-neutral.
 */

#include "runtime.h"
#include "service_auth.h"
#include "service_core.h"
#include "service_server.h"
#include "service_wire.h"

typedef char service_msg_size_check[
    (OA_IPC_MSG_WORDS == SERVICE_MSG_WORDS) ? 1 : -1];

static int service_endpoint_owner_hook(void *ctx, int endpoint) {
    (void)ctx;
    return (int)rt_endpoint_owner(endpoint);
}

static int service_grant_hook(void *ctx, int consumer, int endpoint,
                              unsigned int rights) {
    (void)ctx;
    long rc = rt_cap_grant(consumer, endpoint, rights);
    return (int)rc;
}

static int service_revoke_hook(void *ctx, int consumer, int endpoint,
                               unsigned int rights) {
    (void)ctx;
    (void)rights;
    long rc = rt_cap_revoke(consumer, endpoint);
    return rc < 0 ? (int)rc : 0;
}

static int service_revoke_endpoint_hook(void *ctx, int endpoint) {
    (void)ctx;
    long rc = rt_cap_revoke_endpoint(endpoint);
    return rc < 0 ? (int)rc : 0;
}

static int service_kill_hook(void *ctx, int pid) {
    (void)ctx;
    long rc = rt_kill(pid);
    return rc < 0 ? (int)rc : 0;
}

static int service_spawn_hook(void *ctx, const char *image) {
    (void)ctx;
    long pid = rt_spawn(image);
    return (int)pid;
}

static int task_line_field(const char *line, long len, int index,
                           char *out, unsigned long max) {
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

static int task_field(int pid, int index, char *out, unsigned long max) {
    char buf[2048];
    long n = rt_task_info(buf, sizeof(buf));
    if (n <= 0) {
        return -1;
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
        if (i < n && buf[i] == '\n') {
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
        return task_line_field(buf + start, end - start, index, out, max);
    }
    return -1;
}

static int task_name(int pid, char *out, unsigned long max) {
    return task_field(pid, 2, out, max);
}

static int task_uid(int pid, unsigned int *out) {
    char field[16];
    if (!out || task_field(pid, 9, field, sizeof(field)) != 0) {
        return -1;
    }
    unsigned long value = 0;
    int any = 0;
    for (int i = 0; field[i]; i++) {
        if (field[i] < '0' || field[i] > '9') {
            return -1;
        }
        value = value * 10 + (unsigned long)(field[i] - '0');
        any = 1;
        if (value > 0xffffffffUL) {
            return -1;
        }
    }
    if (!any) {
        return -1;
    }
    *out = (unsigned int)value;
    return 0;
}

static int task_alive_pid(int pid) {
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
        if (value == pid) {
            return 1;
        }
    }
    return 0;
}

static int service_alive_hook(void *ctx, int pid) {
    (void)ctx;
    return task_alive_pid(pid);
}

static int service_authorize_hook(void *ctx, int consumer,
                                  const char *interface_id,
                                  unsigned int rights) {
    (void)ctx;
    char name[16];
    unsigned int uid = 0;
    if (task_name(consumer, name, sizeof(name)) != 0 ||
        task_uid(consumer, &uid) != 0) {
        return -1;
    }
    return oa_service_authorize(name, interface_id, rights, uid);
}

int main(void) {
    static service_t svc;
    static service_server_t server;

    if (service_init(&svc, SERVICE_RUNTIME_MICROKERNEL) < 0) {
        rt_exit(1);
    }

    service_server_hooks_t hooks = {
        .endpoint_owner = service_endpoint_owner_hook,
        .grant = service_grant_hook,
        .revoke = service_revoke_hook,
        .revoke_endpoint = service_revoke_endpoint_hook,
        .authorize = service_authorize_hook,
        .alive = service_alive_hook,
        .kill = service_kill_hook,
        .spawn = service_spawn_hook,
        .ctx = 0,
    };
    service_server_init(&server, &svc, &hooks);

    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_SERVICE, &msg) < 0) {
            break;
        }

        service_msg_t smsg;
        smsg.label = msg.label;
        smsg.from = msg.from;
        smsg.code = 0;
        for (int i = 0; i < SERVICE_MSG_WORDS; i++) {
            smsg.words[i] = msg.words[i];
        }

        service_server_dispatch(&server, &smsg);

        msg.code = smsg.code;
        for (int i = 0; i < SERVICE_MSG_WORDS; i++) {
            msg.words[i] = smsg.words[i];
        }
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }

    rt_exit(1);
    return 0;
}
