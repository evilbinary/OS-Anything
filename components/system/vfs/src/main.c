/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * EL0 VFS service.  The process is only an IPC adapter: fs.v1 messages are
 * translated to the generic vfs_* API from services/vfs.
 */

#include "fs.h"
#include "fs_ipc.h"
#include "mk.h"
#include "runtime_user.h"
#include "vfs.h"

#define VFS_CLIENT_MAX 16

static unsigned char g_vfs_arena[65536];
static oa_runtime_t g_vfs_runtime;
static oa_runtime_table_t g_vfs_caps;
static int g_clients[VFS_CLIENT_MAX];
static int g_client_count;

static int text_eq(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int task_alive(int pid) {
    char buf[256];
    long n = mk_task_info(buf, sizeof(buf));
    if (n <= 0) {
        return 0;
    }
    long i = 0;
    while (i < n) {
        long start = i;
        while (i < n && buf[i] != '\n') {
            i++;
        }
        long end = i;
        if (i < n) {
            i++;
        }
        if (end - start < 4 || !text_eq(buf + start, "pid=", 4)) {
            continue;
        }
        long p = start + 4;
        long value = 0;
        while (p < end && buf[p] >= '0' && buf[p] <= '9') {
            value = value * 10 + (buf[p] - '0');
            p++;
        }
        if (value != pid) {
            continue;
        }
        for (long k = p; k + 11 <= end; k++) {
            if (text_eq(buf + k, " state=", 7)) {
                return !text_eq(buf + k + 7, "dead", 4);
            }
        }
        return 1;
    }
    return 0;
}

static void client_remember(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < g_client_count; i++) {
        if (g_clients[i] == pid) {
            return;
        }
    }
    if (g_client_count < VFS_CLIENT_MAX) {
        g_clients[g_client_count++] = pid;
    }
}

static void client_reap(void) {
    int i = 0;
    while (i < g_client_count) {
        int pid = g_clients[i];
        if (pid > 0 && !task_alive(pid)) {
            vfs_process_cleanup(pid);
            mk_console_puts("[vfs] client gone pid=");
            mk_print_u((unsigned long)pid);
            mk_console_puts("\n");
            for (int j = i; j + 1 < g_client_count; j++) {
                g_clients[j] = g_clients[j + 1];
            }
            g_client_count--;
        } else {
            i++;
        }
    }
}

static int rights_have(const mk_msg_t *msg, unsigned int need) {
    return (msg->rights & need) == need;
}

static int open_rights(unsigned long flags) {
    unsigned int acc = (unsigned int)flags & FS_O_ACCMODE;
    unsigned int need = 0;
    if (acc == FS_O_RDONLY) {
        need = FS_RIGHT_READ;
    } else if (acc == FS_O_RDWR) {
        need = FS_RIGHT_READ | FS_RIGHT_WRITE;
    } else {
        need = FS_RIGHT_WRITE;
    }
    if (flags & (FS_O_CREAT | FS_O_TRUNC | FS_O_APPEND)) {
        need |= FS_RIGHT_WRITE;
    }
    return (int)need;
}

static void msg_get_path(const mk_msg_t *msg, int first, char *out, int max) {
    const unsigned char *src = (const unsigned char *)&msg->words[first];
    int cap = (MK_MSG_WORDS - first) * (int)sizeof(unsigned long);
    int i = 0;
    while (i < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
}

static void put_name(mk_msg_t *msg, int first, const char *name) {
    unsigned char *dst = (unsigned char *)&msg->words[first];
    int cap = (MK_MSG_WORDS - first) * (int)sizeof(unsigned long);
    int i = 0;
    while (name[i] && i + 1 < cap) {
        dst[i] = (unsigned char)name[i];
        i++;
    }
    dst[i] = 0;
}

static void op_open(mk_msg_t *msg) {
    if (!rights_have(msg, (unsigned int)open_rights(msg->words[0]))) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    msg_get_path(msg, 1, path, sizeof(path));
    long fd = vfs_open((int)msg->from, path, (int)msg->words[0]);
    if (fd < 0) {
        msg->code = fd;
        return;
    }
    msg->words[0] = (unsigned long)fd;
}

static void op_read(mk_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    long fd = (long)msg->words[0];
    unsigned long want = msg->words[1];
    if (want > FS_IPC_READ_CHUNK) {
        want = FS_IPC_READ_CHUNK;
    }
    long n = vfs_read((int)msg->from, (int)fd, &msg->words[1], want);
    if (n < 0) {
        msg->code = n;
        return;
    }
    msg->words[0] = (unsigned long)n;
}

static void op_write(mk_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_WRITE)) {
        msg->code = -13;
        return;
    }
    long fd = (long)msg->words[0];
    unsigned long len = msg->words[1];
    if (len > FS_IPC_WRITE_CHUNK) {
        len = FS_IPC_WRITE_CHUNK;
    }
    long n = vfs_write((int)msg->from, (int)fd, &msg->words[2], len);
    if (n < 0) {
        msg->code = n;
        return;
    }
    msg->words[0] = (unsigned long)n;
}

static void op_lseek(mk_msg_t *msg) {
    if (!(msg->rights & (FS_RIGHT_READ | FS_RIGHT_WRITE))) {
        msg->code = -13;
        return;
    }
    long rc = vfs_seek((int)msg->from, (int)msg->words[0],
                       (long)msg->words[1], (int)msg->words[2]);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
}

static void op_close(mk_msg_t *msg) {
    long rc = vfs_close((int)msg->from, (int)msg->words[0]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_stat(mk_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    msg_get_path(msg, 0, path, sizeof(path));
    oa_vfs_stat_t st;
    long rc = vfs_stat((int)msg->from, path, &st);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)st.type;
    msg->words[1] = (unsigned long)st.size;
}

static void op_readdir(mk_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    msg_get_path(msg, 1, path, sizeof(path));
    unsigned long cursor = msg->words[0];
    long fd = vfs_open((int)msg->from, path, 0);
    if (fd < 0) {
        msg->code = fd;
        return;
    }
    oa_vfs_dirent_t entry;
    long rc = 0;
    for (unsigned long i = 0; i <= cursor; i++) {
        rc = vfs_readdir((int)msg->from, (int)fd, &entry);
        if (rc <= 0) {
            break;
        }
    }
    vfs_close((int)msg->from, (int)fd);
    if (rc <= 0) {
        if (rc < 0) {
            msg->code = rc;
        } else {
            msg->words[0] = 0;
        }
        return;
    }
    msg->words[0] = (unsigned long)entry.type;
    unsigned long n = 0;
    while (entry.name[n] && n + 1 < FS_NAME_MAX + 1) {
        n++;
    }
    msg->words[1] = n;
    put_name(msg, 2, entry.name);
}

static void op_mkdir(mk_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    msg_get_path(msg, 0, path, sizeof(path));
    long rc = vfs_mkdir((int)msg->from, path);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_unlink(mk_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    msg_get_path(msg, 0, path, sizeof(path));
    long rc = vfs_unlink((int)msg->from, path);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void handle_request(mk_msg_t *msg) {
    client_remember((int)msg->from);
    client_reap();
    msg->code = 0;
    switch (msg->label) {
    case FS_IPC_OP_OPEN:
        op_open(msg);
        break;
    case FS_IPC_OP_READ:
        op_read(msg);
        break;
    case FS_IPC_OP_WRITE:
        op_write(msg);
        break;
    case FS_IPC_OP_LSEEK:
        op_lseek(msg);
        break;
    case FS_IPC_OP_CLOSE:
        op_close(msg);
        break;
    case FS_IPC_OP_STAT:
        op_stat(msg);
        break;
    case FS_IPC_OP_READDIR:
        op_readdir(msg);
        break;
    case FS_IPC_OP_MKDIR:
        op_mkdir(msg);
        break;
    case FS_IPC_OP_UNLINK:
        op_unlink(msg);
        break;
    default:
        msg->code = -FS_EINVAL;
        break;
    }
}

static void vfs_log(void *ctx, const oa_u8_t *data, oa_u64_t len) {
    (void)ctx;
    mk_console_write((const char *)data, (unsigned long)len);
}

static oa_u64_t vfs_now_ns(void *ctx) {
    (void)ctx;
    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    if (ticks < 0) {
        return 0;
    }
    return (oa_u64_t)ticks * (1000000000ULL / MK_TIMER_HZ);
}

static void vfs_terminate(void *ctx, const oa_u8_t *msg, oa_u64_t len) {
    (void)ctx;
    if (msg && len) {
        mk_console_write((const char *)msg, (unsigned long)len);
    }
    mk_exit(1);
}

int main(void) {
    runtime_user_config_t config = {
        .arena = g_vfs_arena,
        .arena_size = sizeof(g_vfs_arena),
        .log = vfs_log,
        .log_ctx = 0,
        .now_ns = vfs_now_ns,
        .time_ctx = 0,
        .terminate = vfs_terminate,
        .fatal_ctx = 0,
    };
    if (runtime_user_init(&g_vfs_runtime, &g_vfs_caps, &config) != OA_OK) {
        mk_exit(1);
    }
    if (vfs_init() != 0) {
        mk_console_puts("[vfs] init failed\n");
        mk_exit(1);
    }

    mk_console_puts("[vfs] microkernel vfs online\n");
    mk_service_register("vfs", 1, MK_EP_VFS);

    mk_msg_t msg;
    for (;;) {
        if (mk_ipc_recv(MK_EP_VFS, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = MK_OP_REPLY;
        mk_ipc_reply(&msg);
    }
    mk_exit(1);
    return 0;
}
