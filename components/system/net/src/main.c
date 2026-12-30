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
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "net_ipc_wire.generated.h"

static void log_hw(int dev) {
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
    unsigned int speed = 0;
    unsigned int duplex = 0;
    char buf[192];
    (void)net_mac(dev, mac);
    int link = net_link(dev, &speed, &duplex);
    oa_snprintf(buf, sizeof(buf),
                "[net] rp1-gem mac %02x:%02x:%02x:%02x:%02x:%02x "
                "link %u speed %u duplex %u\n",
                (unsigned int)mac[0], (unsigned int)mac[1],
                (unsigned int)mac[2], (unsigned int)mac[3],
                (unsigned int)mac[4], (unsigned int)mac[5],
                link > 0 ? 1U : 0U, speed, duplex);
    rt_console_puts(buf);

    unsigned int info[12];
    int count = net_info(dev, info, 12);
    if (count >= 9) {
        char addr[16];
        if (info[6]) {
            oa_snprintf(addr, sizeof(addr), "%u", info[4]);
        } else {
            addr[0] = '-';
            addr[1] = 0;
        }
        oa_snprintf(buf, sizeof(buf),
                    "[net] rp1-gem mid 0x%x phy %u addr %s id 0x%x "
                    "bmsr 0x%x stat19 0x%x\n",
                    info[0], info[6], addr, info[5], info[7], info[8]);
        rt_console_puts(buf);
    }
    rt_console_puts("[net] rp1-gem online\n");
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

static void op_open(oa_ipc_msg_t *msg) {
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

static void op_close(oa_ipc_msg_t *msg) {
    int rc = net_close((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_attach(oa_ipc_msg_t *msg) {
    if (msg->words[0] != NET_IPC_MAGIC ||
        msg->words[1] != NET_IPC_VERSION || msg->cap == 0) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (rt_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != OA_CAP_OBJ_SHM) {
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
        (void)rt_shm_unmap(session->shm_id, session->va);
    }
    memset(session, 0, sizeof(*session));
    unsigned int va = NET_IPC_SHM_VA +
                      (unsigned int)slot * NET_IPC_SHM_SIZE;
    if (rt_shm_map(object, va, OA_SHM_READ | OA_SHM_WRITE) != 0) {
        msg->code = NET_IPC_NO_MEMORY;
        return;
    }
    session->used = 1;
    session->pid = msg->from;
    session->shm_id = (long)object;
    session->shm_token = msg->cap;
    session->page = (unsigned char *)(unsigned long)va;
    session->va = va;
    msg->code = 0;
}

static void op_mac(oa_ipc_msg_t *msg) {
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

static void op_link(oa_ipc_msg_t *msg) {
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

static void op_info(oa_ipc_msg_t *msg) {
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

static void op_stats(oa_ipc_msg_t *msg) {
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

static void op_read(oa_ipc_msg_t *msg) {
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

static void op_write(oa_ipc_msg_t *msg) {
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
    void (*fn)(oa_ipc_msg_t *msg);
} net_ipc_op_t;

#include "net_ipc_dispatch.generated.h"

static void handle_request(oa_ipc_msg_t *msg) {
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
        rt_console_puts("[net] rp1-gem not ready\n");
    } else {
        log_hw(dev);
    }
    if (oa_service_register("net", 1, OA_EP_NET) != 0) {
        rt_console_puts("[net] service register failed\n");
    }
    for (;;) {
        oa_ipc_msg_t msg;
        if (rt_ipc_recv(OA_EP_NET, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(0);
    return 0;
}
