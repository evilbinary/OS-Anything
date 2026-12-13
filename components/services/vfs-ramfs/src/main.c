/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Ramfs service.  The fs.v1 ABI is function-call; this process owns the
 * IPC endpoint and implements the same operations on the service side.
 */

#include "mk.h"
#include "fs.h"
#include "fs_ipc.h"
#include "runtime_user.h"

#define VFS_MAX_NODES 24
#define VFS_FILE_MAX 512
#define VFS_MAX_HANDLES 16
#define VFS_PATH_BUF 64

typedef struct {
    int used;
    int type;
    int parent;
    int first_child;
    int next_sibling;
    unsigned long size;
    char name[FS_NAME_MAX + 1];
    unsigned char data[VFS_FILE_MAX];
} vfs_node_t;

typedef struct {
    int used;
    long owner;
    int node;
    long offset;
    int flags;
} vfs_handle_t;

static vfs_node_t *g_nodes;
static vfs_handle_t g_handles[VFS_MAX_HANDLES];
static unsigned char g_vfs_arena[16384];
static oa_runtime_t g_vfs_runtime;
static oa_runtime_table_t g_vfs_caps;

static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void str_copy(char *dst, const char *src, int max) {
    int i = 0;
    while (src[i] && i + 1 < max) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int node_create(int parent, const char *name, int type) {
    int index = -1;
    for (int i = 0; i < VFS_MAX_NODES; i++) {
        if (!g_nodes[i].used) {
            index = i;
            break;
        }
    }
    if (index < 0 || parent < 0 || name[0] == 0) {
        return -FS_ENOSPC;
    }
    memset(&g_nodes[index], 0, sizeof(g_nodes[index]));
    g_nodes[index].used = 1;
    g_nodes[index].type = type;
    g_nodes[index].parent = parent;
    g_nodes[index].first_child = -1;
    g_nodes[index].next_sibling = g_nodes[parent].first_child;
    g_nodes[parent].first_child = index;
    str_copy(g_nodes[index].name, name, sizeof(g_nodes[index].name));
    return index;
}

static int node_make_file(int parent, const char *name, const char *text) {
    int node = node_create(parent, name, FS_TYPE_FILE);
    if (node < 0) {
        return node;
    }
    int len = 0;
    while (text[len] && len < VFS_FILE_MAX) {
        g_nodes[node].data[len] = (unsigned char)text[len];
        len++;
    }
    g_nodes[node].size = (unsigned long)len;
    return node;
}

static int node_find_child(int parent, const char *name) {
    for (int child = g_nodes[parent].first_child; child >= 0;
         child = g_nodes[child].next_sibling) {
        if (str_eq(g_nodes[child].name, name)) {
            return child;
        }
    }
    return -1;
}

static int node_lookup(const char *path, int create_type) {
    if (!path || path[0] == 0) {
        return 0;
    }
    int current = 0;
    const char *p = path;
    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            break;
        }
        char name[FS_NAME_MAX + 1];
        int n = 0;
        while (*p && *p != '/' && n < FS_NAME_MAX) {
            name[n++] = *p++;
        }
        name[n] = 0;
        if (*p && *p != '/') {
            while (*p && *p != '/') {
                p++;
            }
            return -FS_ENOENT;
        }
        while (*p == '/') {
            p++;
        }
        int last = *p == 0;
        if (str_eq(name, ".")) {
            continue;
        }
        if (str_eq(name, "..")) {
            if (g_nodes[current].parent >= 0) {
                current = g_nodes[current].parent;
            }
            continue;
        }
        int child = node_find_child(current, name);
        if (child < 0) {
            if (!last || create_type == 0) {
                return -FS_ENOENT;
            }
            child = node_create(current, name, create_type);
            if (child < 0) {
                return child;
            }
        }
        if (!last && g_nodes[child].type != FS_TYPE_DIR) {
            return -FS_ENOTDIR;
        }
        current = child;
    }
    return current;
}

static void node_destroy(int node) {
    int parent = g_nodes[node].parent;
    if (parent >= 0) {
        int *link = &g_nodes[parent].first_child;
        while (*link >= 0 && *link != node) {
            link = &g_nodes[*link].next_sibling;
        }
        if (*link == node) {
            *link = g_nodes[node].next_sibling;
        }
    }
    for (int i = 0; i < VFS_MAX_HANDLES; i++) {
        if (g_handles[i].used && g_handles[i].node == node) {
            g_handles[i].used = 0;
        }
    }
    g_nodes[node].used = 0;
}

static void fs_seed(void) {
    memset(g_nodes, 0, sizeof(vfs_node_t) * VFS_MAX_NODES);
    memset(g_handles, 0, sizeof(g_handles));
    g_nodes[0].used = 1;
    g_nodes[0].type = FS_TYPE_DIR;
    g_nodes[0].parent = -1;
    g_nodes[0].first_child = -1;
    g_nodes[0].next_sibling = -1;
    str_copy(g_nodes[0].name, "/", sizeof(g_nodes[0].name));

    int etc = node_create(0, "etc", FS_TYPE_DIR);
    node_make_file(0, "hello.txt", "hello from microkernel vfs\n");
    node_make_file(0, "readme.txt", "ramfs service over IPC\n");
    if (etc >= 0) {
        node_make_file(etc, "version", "OS-Anything microkernel vfs 0.1\n");
    }
}

static int handle_alloc(long owner, int node, int flags) {
    int slot = -1;
    for (int i = 0; i < VFS_MAX_HANDLES; i++) {
        if (!g_handles[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -FS_ENOSPC;
    }
    if ((flags & FS_O_TRUNC) != 0) {
        g_nodes[node].size = 0;
    }
    g_handles[slot].used = 1;
    g_handles[slot].owner = owner;
    g_handles[slot].node = node;
    g_handles[slot].flags = flags;
    g_handles[slot].offset = (flags & FS_O_APPEND) != 0
                                 ? (long)g_nodes[node].size
                                 : 0;
    return slot + FS_FD_FIRST;
}

static vfs_handle_t *handle_get(long owner, int fd) {
    if (fd < FS_FD_FIRST) {
        return 0;
    }
    int slot = fd - FS_FD_FIRST;
    if (slot < 0 || slot >= VFS_MAX_HANDLES || !g_handles[slot].used ||
        g_handles[slot].owner != owner) {
        return 0;
    }
    return &g_handles[slot];
}

static void msg_get_path(const mk_msg_t *msg, int first, char *out, int max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[first];
    int cap = (MK_MSG_WORDS - first) * (int)sizeof(unsigned long);
    int i = 0;
    while (i < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
}

static void op_open(mk_msg_t *msg) {
    char path[VFS_PATH_BUF];
    msg_get_path(msg, 1, path, sizeof(path));
    int flags = (int)msg->words[0];
    int node = node_lookup(path, 0);
    if (node < 0) {
        if ((flags & FS_O_CREAT) == 0) {
            msg->code = node;
            return;
        }
        node = node_lookup(path, FS_TYPE_FILE);
    }
    if (node < 0) {
        msg->code = node;
        return;
    }
    if (g_nodes[node].type != FS_TYPE_FILE) {
        msg->code = -FS_EISDIR;
        return;
    }
    int fd = handle_alloc(msg->from, node, flags);
    if (fd < 0) {
        msg->code = fd;
        return;
    }
    msg->words[0] = (unsigned long)fd;
}

static void op_read(mk_msg_t *msg) {
    vfs_handle_t *handle = handle_get(msg->from, (int)msg->words[0]);
    if (!handle) {
        msg->code = -FS_EBADF;
        return;
    }
    vfs_node_t *node = &g_nodes[handle->node];
    if (node->type != FS_TYPE_FILE) {
        msg->code = -FS_EISDIR;
        return;
    }
    unsigned long want = msg->words[1];
    if (want > FS_IPC_READ_CHUNK) {
        want = FS_IPC_READ_CHUNK;
    }
    unsigned long offset = (unsigned long)handle->offset;
    if (offset >= node->size) {
        msg->words[0] = 0;
        return;
    }
    unsigned long n = node->size - offset;
    if (n > want) {
        n = want;
    }
    memcpy(&msg->words[1], node->data + offset, n);
    handle->offset += (long)n;
    msg->words[0] = n;
}

static void op_write(mk_msg_t *msg) {
    vfs_handle_t *handle = handle_get(msg->from, (int)msg->words[0]);
    if (!handle) {
        msg->code = -FS_EBADF;
        return;
    }
    if ((handle->flags & FS_O_ACCMODE) == FS_O_RDONLY) {
        msg->code = -FS_EBADF;
        return;
    }
    vfs_node_t *node = &g_nodes[handle->node];
    if (node->type != FS_TYPE_FILE) {
        msg->code = -FS_EISDIR;
        return;
    }
    unsigned long len = msg->words[1];
    if (len > FS_IPC_WRITE_CHUNK) {
        len = FS_IPC_WRITE_CHUNK;
    }
    unsigned long offset = (unsigned long)handle->offset;
    if (offset + len > VFS_FILE_MAX) {
        msg->code = -FS_ENOSPC;
        return;
    }
    memcpy(node->data + offset, &msg->words[2], len);
    handle->offset += (long)len;
    if (handle->offset > (long)node->size) {
        node->size = (unsigned long)handle->offset;
    }
    msg->words[0] = len;
}

static void op_lseek(mk_msg_t *msg) {
    vfs_handle_t *handle = handle_get(msg->from, (int)msg->words[0]);
    if (!handle) {
        msg->code = -FS_EBADF;
        return;
    }
    long offset = (long)msg->words[1];
    int whence = (int)msg->words[2];
    long base = 0;
    if (whence == FS_SEEK_CUR) {
        base = handle->offset;
    } else if (whence == FS_SEEK_END) {
        base = (long)g_nodes[handle->node].size;
    } else if (whence != FS_SEEK_SET) {
        msg->code = -FS_EINVAL;
        return;
    }
    long next = base + offset;
    if (next < 0) {
        msg->code = -FS_EINVAL;
        return;
    }
    handle->offset = next;
    msg->words[0] = (unsigned long)next;
}

static void op_close(mk_msg_t *msg) {
    vfs_handle_t *handle = handle_get(msg->from, (int)msg->words[0]);
    if (!handle) {
        msg->code = -FS_EBADF;
        return;
    }
    handle->used = 0;
}

static void op_stat(mk_msg_t *msg) {
    char path[VFS_PATH_BUF];
    msg_get_path(msg, 0, path, sizeof(path));
    int node = node_lookup(path, 0);
    if (node < 0) {
        msg->code = node;
        return;
    }
    msg->words[0] = (unsigned long)g_nodes[node].type;
    msg->words[1] = g_nodes[node].size;
}

static void op_readdir(mk_msg_t *msg) {
    char path[VFS_PATH_BUF];
    msg_get_path(msg, 1, path, sizeof(path));
    int node = node_lookup(path, 0);
    if (node < 0) {
        msg->code = node;
        return;
    }
    if (g_nodes[node].type != FS_TYPE_DIR) {
        msg->code = -FS_ENOTDIR;
        return;
    }
    unsigned long cursor = msg->words[0];
    int child = g_nodes[node].first_child;
    unsigned long index = 0;
    while (child >= 0 && index < cursor) {
        child = g_nodes[child].next_sibling;
        index++;
    }
    if (child < 0) {
        msg->words[0] = 0;
        return;
    }
    int len = 0;
    while (g_nodes[child].name[len]) {
        len++;
    }
    msg->words[0] = (unsigned long)g_nodes[child].type;
    msg->words[1] = (unsigned long)len;
    memcpy(&msg->words[2], g_nodes[child].name, (unsigned long)len);
}

static void op_mkdir(mk_msg_t *msg) {
    char path[VFS_PATH_BUF];
    msg_get_path(msg, 0, path, sizeof(path));
    if (node_lookup(path, 0) >= 0) {
        msg->code = -FS_EEXIST;
        return;
    }
    int node = node_lookup(path, FS_TYPE_DIR);
    if (node < 0) {
        msg->code = node;
    }
}

static void op_unlink(mk_msg_t *msg) {
    char path[VFS_PATH_BUF];
    msg_get_path(msg, 0, path, sizeof(path));
    int node = node_lookup(path, 0);
    if (node < 0) {
        msg->code = node;
        return;
    }
    if (node == 0) {
        msg->code = -FS_EINVAL;
        return;
    }
    if (g_nodes[node].type == FS_TYPE_DIR) {
        msg->code = -FS_EISDIR;
        return;
    }
    node_destroy(node);
}

static void handle_request(mk_msg_t *msg) {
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

    oa_iface_t mem_cap;
    if (g_vfs_runtime.ops->get_cap(&g_vfs_runtime, OA_CAP_MEM, 0,
                                   &mem_cap) != OA_OK) {
        mk_exit(1);
    }
    const oa_mem_ops_t *mem = (const oa_mem_ops_t *)mem_cap.ops;
    void *nodes = 0;
    if (mem->alloc(mem_cap.ctx, sizeof(vfs_node_t) * VFS_MAX_NODES, 8,
                   OA_ALLOC_ZERO, &nodes) != OA_OK) {
        mk_exit(1);
    }
    g_nodes = (vfs_node_t *)nodes;
    fs_seed();

    static const char online[] = "[vfs-ramfs] microkernel vfs online\n";
    oa_iface_t log_cap;
    if (g_vfs_runtime.ops->get_cap(&g_vfs_runtime, OA_CAP_LOG, 0,
                                   &log_cap) == OA_OK) {
        const oa_log_ops_t *log = (const oa_log_ops_t *)log_cap.ops;
        log->write(log_cap.ctx, OA_LOG_INFO, (const oa_u8_t *)online,
                   sizeof(online) - 1);
    }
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
