/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-17
 *
 * EL0 net service.  It links the net.v1 user driver (rp1-gem) directly, owns
 * the net endpoint, prints the GEM MAC/link diagnostics and answers IPC
 * operations for MAC/link/info/stats and raw frame read/write.  Each client
 * attaches one 4 KiB SHM page for frame and array transfers.
 */

#include "net.h"
#include "net_ipc.h"
#include "mk.h"
#include "net_ipc_wire.generated.h"

typedef struct {
    char *buf;
    unsigned long len;
    unsigned long max;
} net_line_t;

static void line_putc(net_line_t *line, char c) {
    if (line->len + 1 < line->max) {
        line->buf[line->len++] = c;
    }
}

static void line_puts(net_line_t *line, const char *text) {
    while (*text) {
        line_putc(line, *text++);
    }
}

static void line_put_u(net_line_t *line, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        line_putc(line, tmp[--n]);
    }
}

static void line_put_hex(net_line_t *line, unsigned long value) {
    static const char hex[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    if (value == 0) {
        line_putc(line, '0');
        return;
    }
    while (value > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = hex[value & 0xfU];
        value >>= 4;
    }
    while (n > 0) {
        line_putc(line, tmp[--n]);
    }
}

static void log_hw(int dev) {
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
    unsigned int speed = 0;
    unsigned int duplex = 0;
    char buf[192];
    net_line_t line = {buf, 0, sizeof(buf)};
    (void)net_mac(dev, mac);
    int link = net_link(dev, &speed, &duplex);
    line_puts(&line, "[net] rp1-gem mac ");
    for (int i = 0; i < 6; i++) {
        if (i) {
            line_putc(&line, ':');
        }
        line_put_hex(&line, mac[i]);
    }
    line_puts(&line, " link ");
    line_put_u(&line, link > 0 ? 1U : 0U);
    line_puts(&line, " speed ");
    line_put_u(&line, speed);
    line_puts(&line, " duplex ");
    line_put_u(&line, duplex);
    line_putc(&line, '\n');
    mk_console_write(buf, line.len);

    unsigned int info[12];
    int count = net_info(dev, info, 12);
    if (count >= 9) {
        line.len = 0;
        line_puts(&line, "[net] rp1-gem mid 0x");
        line_put_hex(&line, info[0]);
        line_puts(&line, " phy ");
        line_put_u(&line, info[6]);
        line_puts(&line, " addr ");
        if (info[6]) {
            line_put_u(&line, info[4]);
        } else {
            line_putc(&line, '-');
        }
        line_puts(&line, " id 0x");
        line_put_hex(&line, info[5]);
        line_puts(&line, " bmsr 0x");
        line_put_hex(&line, info[7]);
        line_puts(&line, " stat19 0x");
        line_put_hex(&line, info[8]);
        line_putc(&line, '\n');
        mk_console_write(buf, line.len);
    }
    mk_console_puts("[net] rp1-gem online\n");
}

#define NET_SESSIONS 8

typedef struct {
    int used;
    long pid;
    long shm_id;
    unsigned int shm_token;
    unsigned char *page;
    unsigned int va;
} net_session_t;

static net_session_t g_sessions[NET_SESSIONS];

static net_session_t *session_find(long pid) {
    for (int i = 0; i < NET_SESSIONS; i++) {
        if (g_sessions[i].used && g_sessions[i].pid == pid) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static net_session_t *session_alloc(long pid) {
    net_session_t *existing = session_find(pid);
    if (existing) {
        return existing;
    }
    for (int i = 0; i < NET_SESSIONS; i++) {
        if (!g_sessions[i].used) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static void op_open(mk_msg_t *msg) {
    char name[NET_IPC_NAME_MAX];
    if (net_ipc_decode_open_name(msg, name, sizeof(name)) < 0) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    int dev = net_open(name);
    if (dev < 0) {
        msg->code = dev;
        return;
    }
    msg->words[0] = (unsigned long)dev;
    msg->code = 0;
}

static void op_close(mk_msg_t *msg) {
    int rc = net_close((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_attach(mk_msg_t *msg) {
    if (msg->words[0] != NET_IPC_MAGIC ||
        msg->words[1] != NET_IPC_VERSION || msg->cap == 0) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (mk_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != MK_CAP_OBJ_SHM) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    net_session_t *session = session_alloc(msg->from);
    if (!session) {
        msg->code = NET_IPC_NO_MEMORY;
        return;
    }
    int slot = (int)(session - g_sessions);
    if (session->shm_id > 0 && session->va != 0) {
        (void)mk_shm_unmap(session->shm_id, session->va);
    }
    memset(session, 0, sizeof(*session));
    unsigned int va = NET_IPC_SHM_VA +
                      (unsigned int)slot * NET_IPC_SHM_SIZE;
    if (mk_shm_map(object, va, MK_SHM_READ | MK_SHM_WRITE) != 0) {
        msg->code = NET_IPC_NO_MEMORY;
        return;
    }
    session->used = 1;
    session->pid = msg->from;
    session->shm_id = (long)object;
    session->shm_token = msg->cap;
    session->page = (unsigned char *)va;
    session->va = va;
    msg->code = 0;
}

static void op_mac(mk_msg_t *msg) {
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
    int rc = net_mac((int)msg->words[0], mac);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    unsigned long packed = 0;
    for (int i = 0; i < 6; i++) {
        packed |= (unsigned long)mac[i] << (8 * i);
    }
    msg->words[0] = packed;
    msg->code = 0;
}

static void op_link(mk_msg_t *msg) {
    unsigned int speed = 0;
    unsigned int duplex = 0;
    int rc = net_link((int)msg->words[0], &speed, &duplex);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->words[1] = speed;
    msg->words[2] = duplex;
    msg->code = 0;
}

static void op_info(mk_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned int count = (unsigned int)msg->words[1];
    if (count > NET_IPC_INFO_MAX) {
        count = NET_IPC_INFO_MAX;
    }
    int rc = net_info((int)msg->words[0],
                      (unsigned int *)session->page, count);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void op_stats(mk_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned int count = (unsigned int)msg->words[1];
    if (count > NET_IPC_STATS_MAX) {
        count = NET_IPC_STATS_MAX;
    }
    int rc = net_stats((int)msg->words[0],
                       (unsigned int *)session->page, count);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void op_read(mk_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned long len = msg->words[1];
    if (len == 0 || len > NET_IPC_SHM_SIZE) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    int rc = net_read((int)msg->words[0], session->page,
                      (unsigned int)len);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void op_write(mk_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned long len = msg->words[1];
    if (len == 0 || len > NET_IPC_SHM_SIZE) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    int rc = net_write((int)msg->words[0], session->page,
                       (unsigned int)len);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(mk_msg_t *msg);
} net_ipc_op_t;

#include "net_ipc_dispatch.generated.h"

static void handle_request(mk_msg_t *msg) {
    msg->code = 0;
    for (unsigned int i = 0; i < NET_IPC_DISPATCH_COUNT; i++) {
        if (g_net_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_net_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = NET_IPC_INVALID;
}

int main(void) {
    int dev = net_open(0);
    if (dev < 0) {
        mk_console_puts("[net] rp1-gem not ready\n");
    } else {
        log_hw(dev);
    }
    if (mk_service_register("net", 1, MK_EP_NET) != 0) {
        mk_console_puts("[net] service register failed\n");
    }
    for (;;) {
        mk_msg_t msg;
        if (mk_ipc_recv(MK_EP_NET, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(0);
    return 0;
}
