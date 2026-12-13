/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "vfs.h"
#include "runtime.h"
#include "oafs.h"
#include "oafs2.h"
#include "fat32.h"
#include "ext2.h"
#include "pmm.h"
#include "string.h"

#define OA_VFS_MAX_NODES 24
#define OA_VFS_FILE_MAX 1024
#define OA_VFS_PATH_MAX 160
#define OA_VFS_PID_BUCKETS 64

typedef struct {
    int used;
    int type;
    int parent;
    int first_child;
    int next_sibling;
    unsigned long size;
    char name[OA_VFS_NAME_MAX + 1];
    unsigned char data[OA_VFS_FILE_MAX];
} oa_vfs_node_t;

typedef struct {
    int used;
    int fs;
    int node;
    int flags;
    long offset;
} oa_vfs_fd_t;

#define OA_VFS_SNAPSHOT_MAGIC 0x31534656U
#define OA_VFS_SNAPSHOT_VERSION 1U

typedef struct {
    unsigned int magic;
    unsigned int version;
    unsigned int nodes;
    unsigned int reserved;
    oa_vfs_node_t data[OA_VFS_MAX_NODES];
} oa_vfs_snapshot_t;

typedef struct oa_vfs_proc {
    int pid;
    oa_vfs_fd_t fds[OA_VFS_MAX_FDS];
    char cwd[OA_VFS_PATH_MAX];
    struct oa_vfs_proc *next;
} oa_vfs_proc_t;

#define OA_VFS_FS_RAMFS 0
#define OA_VFS_FS_OAFS2 1
#define OA_VFS_FS_FAT32 2
#define OA_VFS_FS_EXT2 3
#define OA_VFS_MOUNT_MAX 4

static oa_runtime_t *g_rt;
static const oa_mem_ops_t *g_mem_ops;
static void *g_mem_ctx;

static oa_vfs_node_t g_nodes[OA_VFS_MAX_NODES];
static oa_vfs_proc_t *g_procs[OA_VFS_PID_BUCKETS];
static oa_vfs_snapshot_t g_snapshot;
static int g_persist;

static oa_vfs_proc_t *vfs_proc(int pid, int create) {
    if (pid <= 0) {
        return 0;
    }
    unsigned int bucket = (unsigned int)pid % OA_VFS_PID_BUCKETS;
    for (oa_vfs_proc_t *p = g_procs[bucket]; p; p = p->next) {
        if (p->pid == pid) {
            return p;
        }
    }
    if (!create) {
        return 0;
    }
    void *mem = 0;
    if (g_mem_ops) {
        if (g_mem_ops->alloc(g_mem_ctx, 4096, 4096, OA_ALLOC_ZERO, &mem) !=
            OA_OK) {
            return 0;
        }
    } else {
        mem = pmm_alloc();
    }
    oa_vfs_proc_t *p = (oa_vfs_proc_t *)mem;
    if (!p) {
        return 0;
    }
    memset(p, 0, 4096);
    p->pid = pid;
    p->cwd[0] = '/';
    p->cwd[1] = 0;
    for (int fd = 0; fd < OA_VFS_MAX_FDS; fd++) {
        p->fds[fd].fs = OA_VFS_FS_RAMFS;
        p->fds[fd].node = -1;
    }
    p->next = g_procs[bucket];
    g_procs[bucket] = p;
    return p;
}

#define VFS_FDS(pid) (vfs_proc((pid), 1)->fds)
#define VFS_CWD(pid) (vfs_proc((pid), 1)->cwd)

#define OA_VFS_CACHE_PAGES 32

typedef struct {
    int used;
    int fs;
    int node;
    unsigned long page;
    unsigned long pa;
    unsigned long age;
} oa_vfs_cache_t;

static oa_vfs_cache_t g_cache[OA_VFS_CACHE_PAGES];
static unsigned long g_cache_age;

typedef struct {
    char path[16];
    int fs;
    int root;
} oa_vfs_mount_t;

static oa_vfs_mount_t g_mounts[OA_VFS_MOUNT_MAX];
static int g_mount_count;

static int valid_pid(int pid) {
    return pid > 0 && vfs_proc(pid, 1) != 0;
}

static unsigned long text_len(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int oa_streq(const char *a, const char *b) {
    return strcmp(a, b) == 0;
}

static int copy_name(char *dst, const char *src) {
    int i = 0;
    while (src[i]) {
        if (i >= OA_VFS_NAME_MAX) {
            return -36;
        }
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
    return 0;
}

static int append_component(char *out, unsigned long *pos, unsigned long len,
                            const char *comp, int n) {
    if (*pos + (unsigned long)n + 2 > len) {
        return -36;
    }
    if (*pos > 0) {
        out[(*pos)++] = '/';
    }
    memcpy(out + *pos, comp, (unsigned long)n);
    *pos += (unsigned long)n;
    out[*pos] = 0;
    return 0;
}

static int normalize_path(const char *in, char *out, unsigned long len) {
    if (!in || in[0] != '/' || !out || len < 2) {
        return -22;
    }
    char temp[OA_VFS_PATH_MAX];
    unsigned long pos = 0;
    temp[0] = 0;
    const char *p = in;
    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            break;
        }
        char comp[64];
        int n = 0;
        while (*p && *p != '/') {
            if (n >= (int)sizeof(comp) - 1) {
                return -36;
            }
            comp[n++] = *p++;
        }
        comp[n] = 0;
        if (oa_streq(comp, ".")) {
            continue;
        }
        if (oa_streq(comp, "..")) {
            while (pos > 0 && temp[pos - 1] != '/') {
                pos--;
            }
            if (pos > 0) {
                pos--;
            }
            temp[pos] = 0;
            continue;
        }
        int rc = append_component(temp, &pos, sizeof(temp), comp, n);
        if (rc < 0) {
            return rc;
        }
    }
    if (pos == 0) {
        if (len < 2) {
            return -34;
        }
        out[0] = '/';
        out[1] = 0;
        return 0;
    }
    if (pos + 2 > len) {
        return -34;
    }
    out[0] = '/';
    memcpy(out + 1, temp, pos);
    out[pos + 1] = 0;
    return 0;
}

static int make_abs_path(int pid, const char *path, char *out,
                         unsigned long len) {
    if (!valid_pid(pid) || !path || !path[0] || !out || len < 2) {
        return -22;
    }
    char raw[OA_VFS_PATH_MAX];
    if (path[0] == '/') {
        unsigned long n = text_len(path);
        if (n + 1 > sizeof(raw)) {
            return -36;
        }
        memcpy(raw, path, n + 1);
    } else {
        const char *cwd = VFS_CWD(pid);
        unsigned long c = text_len(cwd);
        unsigned long p = text_len(path);
        if (c + p + 2 > sizeof(raw)) {
            return -36;
        }
        memcpy(raw, cwd, c);
        unsigned long pos = c;
        if (pos == 0 || raw[pos - 1] != '/') {
            raw[pos++] = '/';
        }
        memcpy(raw + pos, path, p + 1);
    }
    return normalize_path(raw, out, len);
}

static int path_is_cwd_prefix(const char *path) {
    unsigned long n = text_len(path);
    for (int bucket = 0; bucket < OA_VFS_PID_BUCKETS; bucket++) {
        for (oa_vfs_proc_t *p = g_procs[bucket]; p; p = p->next) {
            const char *cwd = p->cwd;
            if (oa_streq(cwd, path)) {
                return 1;
            }
            if (n > 0 && text_len(cwd) > n && cwd[n] == '/') {
                int match = 1;
                for (unsigned long i = 0; i < n; i++) {
                    if (cwd[i] != path[i]) {
                        match = 0;
                        break;
                    }
                }
                if (match) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int find_child(int parent, const char *name) {
    for (int child = g_nodes[parent].first_child; child >= 0;
         child = g_nodes[child].next_sibling) {
        if (oa_streq(g_nodes[child].name, name)) {
            return child;
        }
    }
    return -1;
}

static int alloc_node(void) {
    for (int i = 1; i < OA_VFS_MAX_NODES; i++) {
        if (!g_nodes[i].used) {
            return i;
        }
    }
    return -28;
}

static int create_node(int parent, const char *name, int type) {
    if (parent < 0 || parent >= OA_VFS_MAX_NODES || !g_nodes[parent].used ||
        g_nodes[parent].type != OA_VFS_TYPE_DIR || !name || !name[0]) {
        return -22;
    }
    int node = alloc_node();
    if (node < 0) {
        return node;
    }
    int rc = copy_name(g_nodes[node].name, name);
    if (rc < 0) {
        return rc;
    }
    g_nodes[node].used = 1;
    g_nodes[node].type = type;
    g_nodes[node].parent = parent;
    g_nodes[node].first_child = -1;
    g_nodes[node].next_sibling = g_nodes[parent].first_child;
    g_nodes[node].size = 0;
    memset(g_nodes[node].data, 0, OA_VFS_FILE_MAX);
    g_nodes[parent].first_child = node;
    return node;
}

static void unlink_node(int parent, int node) {
    int link = g_nodes[parent].first_child;
    int prev = -1;
    while (link >= 0) {
        if (link == node) {
            if (prev < 0) {
                g_nodes[parent].first_child = g_nodes[node].next_sibling;
            } else {
                g_nodes[prev].next_sibling = g_nodes[node].next_sibling;
            }
            break;
        }
        prev = link;
        link = g_nodes[link].next_sibling;
    }
    g_nodes[node].used = 0;
    g_nodes[node].parent = -1;
    g_nodes[node].first_child = -1;
    g_nodes[node].next_sibling = -1;
    g_nodes[node].size = 0;
}

static int make_file(const char *name, const char *data, unsigned long size) {
    int node = create_node(0, name, OA_VFS_TYPE_FILE);
    if (node < 0) {
        return node;
    }
    if (size > OA_VFS_FILE_MAX) {
        size = OA_VFS_FILE_MAX;
    }
    memcpy(g_nodes[node].data, data, size);
    g_nodes[node].size = size;
    return node;
}

static int resolve_parent(int start, const char *path, int *parent_out, char *leaf_out) {
    if (!path || !path[0] || !parent_out || !leaf_out) {
        return -22;
    }
    if (start < 0 || start >= OA_VFS_MAX_NODES || !g_nodes[start].used) {
        return -22;
    }
    int cur = start;
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            *parent_out = cur;
            leaf_out[0] = 0;
            return 0;
        }

        char comp[OA_VFS_NAME_MAX + 1];
        int n = 0;
        while (*p && *p != '/') {
            if (n >= OA_VFS_NAME_MAX) {
                return -36;
            }
            comp[n++] = *p++;
        }
        comp[n] = 0;

        const char *q = p;
        while (*q == '/') {
            q++;
        }
        int more = *q != 0;

        if (oa_streq(comp, ".")) {
            if (!more) {
                *parent_out = cur;
                leaf_out[0] = 0;
                return 0;
            }
            continue;
        }
        if (oa_streq(comp, "..")) {
            int up = g_nodes[cur].parent;
            cur = up >= 0 ? up : 0;
            if (!more) {
                *parent_out = cur;
                leaf_out[0] = 0;
                return 0;
            }
            continue;
        }

        int child = find_child(cur, comp);
        if (child >= 0) {
            if (more) {
                if (g_nodes[child].type != OA_VFS_TYPE_DIR) {
                    return -20;
                }
                cur = child;
                continue;
            }
            *parent_out = cur;
            return copy_name(leaf_out, comp);
        }
        if (more) {
            return -2;
        }
        *parent_out = cur;
        return copy_name(leaf_out, comp);
    }
}

static int resolve_node(int start, const char *path) {
    int parent = -1;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent(start, path, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return parent;
    }
    int node = find_child(parent, leaf);
    return node >= 0 ? node : -2;
}

static int mount_add(const char *path, int fs, int root) {
    if (g_mount_count >= OA_VFS_MOUNT_MAX || !path || path[0] != '/') {
        return -28;
    }
    unsigned long n = text_len(path);
    if (n + 1 > sizeof(g_mounts[0].path)) {
        return -36;
    }
    memcpy(g_mounts[g_mount_count].path, path, n + 1);
    g_mounts[g_mount_count].fs = fs;
    g_mounts[g_mount_count].root = root;
    g_mount_count++;
    return 0;
}

static int mount_lookup(const char *path, int *fs, const char **rel) {
    if (!path || path[0] != '/') {
        return 0;
    }
    int best = -1;
    unsigned long best_len = 0;
    for (int i = 0; i < g_mount_count; i++) {
        const char *mp = g_mounts[i].path;
        unsigned long len = text_len(mp);
        if (len < best_len) {
            continue;
        }
        int match = 1;
        for (unsigned long j = 0; j < len; j++) {
            if (path[j] != mp[j]) {
                match = 0;
                break;
            }
        }
        if (!match || (path[len] != 0 && path[len] != '/')) {
            continue;
        }
        best = i;
        best_len = len;
    }
    if (best < 0) {
        return 0;
    }
    *fs = g_mounts[best].fs;
    const char *r = path + best_len;
    if (*r == 0) {
        r = "/";
    }
    *rel = r;
    return 1;
}

static int ensure_mount_dir(const char *path) {
    if (!path || path[0] != '/' || path[1] == 0) {
        return -22;
    }
    char name[OA_VFS_NAME_MAX + 1];
    int n = 0;
    const char *p = path + 1;
    while (*p && *p != '/') {
        if (n >= OA_VFS_NAME_MAX) {
            return -36;
        }
        name[n++] = *p++;
    }
    name[n] = 0;
    if (*p != 0) {
        return -22;
    }
    int node = find_child(0, name);
    if (node < 0) {
        node = create_node(0, name, OA_VFS_TYPE_DIR);
        return node < 0 ? node : 1;
    }
    return g_nodes[node].type == OA_VFS_TYPE_DIR ? 0 : -17;
}

static int fd_alloc(int pid, int fs, int node, int flags, long offset) {
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        if (!VFS_FDS(pid)[fd].used) {
            VFS_FDS(pid)[fd].used = 1;
            VFS_FDS(pid)[fd].fs = fs;
            VFS_FDS(pid)[fd].node = node;
            VFS_FDS(pid)[fd].flags = flags;
            VFS_FDS(pid)[fd].offset = offset;
            return fd;
        }
    }
    return -24;
}

static int snapshot_node_valid(const oa_vfs_node_t *node) {
    if (!node->used) {
        return 1;
    }
    if (node->type != OA_VFS_TYPE_FILE && node->type != OA_VFS_TYPE_DIR) {
        return 0;
    }
    if (node->parent < -1 || node->parent >= OA_VFS_MAX_NODES) {
        return 0;
    }
    if (node->first_child < -1 || node->first_child >= OA_VFS_MAX_NODES) {
        return 0;
    }
    if (node->next_sibling < -1 || node->next_sibling >= OA_VFS_MAX_NODES) {
        return 0;
    }
    if (node->size > OA_VFS_FILE_MAX ||
        node->name[OA_VFS_NAME_MAX] != 0) {
        return 0;
    }
    return 1;
}

static int snapshot_valid(void) {
    if (g_snapshot.magic != OA_VFS_SNAPSHOT_MAGIC ||
        g_snapshot.version != OA_VFS_SNAPSHOT_VERSION ||
        g_snapshot.nodes != OA_VFS_MAX_NODES) {
        return 0;
    }
    if (!g_snapshot.data[0].used ||
        g_snapshot.data[0].type != OA_VFS_TYPE_DIR ||
        g_snapshot.data[0].parent != -1) {
        return 0;
    }
    for (int i = 0; i < OA_VFS_MAX_NODES; i++) {
        if (!snapshot_node_valid(&g_snapshot.data[i])) {
            return 0;
        }
    }
    return 1;
}

static void vfs_persist(void) {
    if (!g_persist) {
        return;
    }
    g_snapshot.magic = OA_VFS_SNAPSHOT_MAGIC;
    g_snapshot.version = OA_VFS_SNAPSHOT_VERSION;
    g_snapshot.nodes = OA_VFS_MAX_NODES;
    g_snapshot.reserved = 0;
    memcpy(g_snapshot.data, g_nodes, sizeof(g_nodes));
    oafs_save(&g_snapshot, sizeof(g_snapshot));
}

int vfs_init(void) {
    g_rt = runtime_default();
    g_mem_ops = 0;
    g_mem_ctx = 0;
    if (g_rt && g_rt->ops && g_rt->ops->get_cap) {
        oa_iface_t cap;
        if (g_rt->ops->get_cap(g_rt, OA_CAP_MEM, 0, &cap) == OA_OK) {
            g_mem_ops = (const oa_mem_ops_t *)cap.ops;
            g_mem_ctx = cap.ctx;
        }
    }

    memset(g_nodes, 0, sizeof(g_nodes));
    memset(g_procs, 0, sizeof(g_procs));

    g_nodes[0].used = 1;
    g_nodes[0].type = OA_VFS_TYPE_DIR;
    g_nodes[0].parent = -1;
    g_nodes[0].first_child = -1;
    g_nodes[0].next_sibling = -1;
    g_nodes[0].name[0] = '/';
    g_nodes[0].name[1] = 0;

    make_file("hello.txt", "hello from ramfs\n", 17);
    make_file("motd", "OS-Anything ramfs\n", 18);
    create_node(0, "tmp", OA_VFS_TYPE_DIR);

    g_persist = 0;
    if (oafs_init() == 0) {
        long loaded = oafs_load(&g_snapshot, sizeof(g_snapshot));
        int restored = loaded > 0 && snapshot_valid();
        if (restored) {
            memcpy(g_nodes, g_snapshot.data, sizeof(g_nodes));
        }
        g_persist = 1;
        if (!restored) {
            vfs_persist();
        }
    }

    g_mount_count = 0;
    int changed = 0;
    if (oafs2_mount() == 0) {
        mount_add("/mnt", OA_VFS_FS_OAFS2, 0);
    }
    if (fat32_mount() == 0) {
        int root = fat32_lookup("/");
        if (root >= 0) {
            mount_add("/fat", OA_VFS_FS_FAT32, root);
        }
    }
    if (ext2_mount() == 0) {
        int root = ext2_lookup("/");
        if (root >= 0) {
            mount_add("/ext2", OA_VFS_FS_EXT2, root);
        }
    }
    for (int i = 0; i < g_mount_count;) {
        int rc = ensure_mount_dir(g_mounts[i].path);
        if (rc < 0) {
            g_mounts[i] = g_mounts[--g_mount_count];
        } else {
            if (rc > 0) {
                changed = 1;
            }
            i++;
        }
    }
    if (changed && g_persist) {
        vfs_persist();
    }
    return 0;
}

int vfs_open(int pid, const char *path, int flags) {
    if (!valid_pid(pid)) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    int mfs = 0;
    const char *rel = 0;
    if (mount_lookup(abspath, &mfs, &rel)) {
        int access = flags & OA_VFS_O_ACCMODE;
        if (access > OA_VFS_O_RDWR) {
            return -22;
        }
        if (mfs == OA_VFS_FS_OAFS2) {
            int ino = oafs2_lookup(rel);
            if (ino == -2) {
                if (!(flags & OA_VFS_O_CREAT)) {
                    return -2;
                }
                int parent = -1;
                char name[OA_OAFS2_NAME_MAX + 1];
                int rc = oafs2_lookup_parent(rel, &parent, name, sizeof(name));
                if (rc < 0) {
                    return rc;
                }
                rc = oafs2_create_file(parent, name, &ino);
                if (rc < 0) {
                    return rc;
                }
            } else if (ino < 0) {
                return ino;
            } else if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
                       (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
                return -17;
            }

            oa_oafs2_stat_t st;
            if (oafs2_stat(ino, &st) != 0) {
                return -5;
            }
            if (st.type == OA_OAFS2_TYPE_DIR) {
                if (access != OA_VFS_O_RDONLY) {
                    return -21;
                }
            } else if ((flags & OA_VFS_O_TRUNC) && access != OA_VFS_O_RDONLY) {
                int rc = oafs2_truncate(ino, 0);
                if (rc < 0) {
                    return rc;
                }
                st.size = 0;
            }
            return fd_alloc(pid, OA_VFS_FS_OAFS2, ino, flags,
                            (flags & OA_VFS_O_APPEND) ? (long)st.size : 0);
        }

        if (mfs == OA_VFS_FS_FAT32) {
            int handle = fat32_lookup(rel);
            if (handle == -2) {
                if (!(flags & OA_VFS_O_CREAT)) {
                    return -2;
                }
                int parent = -1;
                char name[OA_FAT32_NAME_MAX + 1];
                int rc = fat32_lookup_parent(rel, &parent, name, sizeof(name));
                if (rc < 0) {
                    return rc;
                }
                handle = fat32_create_file(parent, name);
                if (handle < 0) {
                    return handle;
                }
            } else if (handle < 0) {
                return handle;
            } else if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
                       (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
                return -17;
            }
            oa_fat32_stat_t st;
            if (fat32_stat(handle, &st) != 0) {
                return -5;
            }
            if (st.type == OA_FAT32_TYPE_DIR) {
                if (access != OA_VFS_O_RDONLY) {
                    return -21;
                }
            } else if ((flags & OA_VFS_O_TRUNC) && access != OA_VFS_O_RDONLY) {
                int rc = fat32_truncate(handle, 0);
                if (rc < 0) {
                    return rc;
                }
                st.size = 0;
            }
            return fd_alloc(pid, OA_VFS_FS_FAT32, handle, flags,
                            (flags & OA_VFS_O_APPEND) ? (long)st.size : 0);
        }
        if (mfs == OA_VFS_FS_EXT2) {
            int ino = ext2_lookup(rel);
            if (ino == -2) {
                if (!(flags & OA_VFS_O_CREAT)) {
                    return -2;
                }
                int parent = -1;
                char name[OA_EXT2_NAME_MAX + 1];
                int rc = ext2_lookup_parent(rel, &parent, name, sizeof(name));
                if (rc < 0) {
                    return rc;
                }
                ino = ext2_create_file(parent, name);
                if (ino < 0) {
                    return ino;
                }
            } else if (ino < 0) {
                return ino;
            } else if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
                       (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
                return -17;
            }
            oa_ext2_stat_t st;
            if (ext2_stat(ino, &st) != 0) {
                return -5;
            }
            if (st.type == OA_EXT2_TYPE_DIR) {
                if (access != OA_VFS_O_RDONLY) {
                    return -21;
                }
            } else if ((flags & OA_VFS_O_TRUNC) && access != OA_VFS_O_RDONLY) {
                int rc = ext2_truncate(ino, 0);
                if (rc < 0) {
                    return rc;
                }
                st.size = 0;
            }
            return fd_alloc(pid, OA_VFS_FS_EXT2, ino, flags,
                            (flags & OA_VFS_O_APPEND) ? (long)st.size : 0);
        }
        return -30;
    }

    int access = flags & OA_VFS_O_ACCMODE;
    if (access > OA_VFS_O_RDWR) {
        return -22;
    }

    int parent = -1;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent(0, abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }

    int node;
    int changed = 0;
    if (!leaf[0]) {
        if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
            (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
            return -17;
        }
        node = parent;
    } else {
        node = find_child(parent, leaf);
        if (node < 0) {
            if (!(flags & OA_VFS_O_CREAT)) {
                return -2;
            }
            node = create_node(parent, leaf, OA_VFS_TYPE_FILE);
            if (node < 0) {
                return node;
            }
            changed = 1;
        } else if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
                   (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
            return -17;
        }
    }

    if (g_nodes[node].type == OA_VFS_TYPE_DIR) {
        if (access != OA_VFS_O_RDONLY) {
            return -21;
        }
    } else if ((flags & OA_VFS_O_TRUNC) && access != OA_VFS_O_RDONLY) {
        g_nodes[node].size = 0;
        changed = 1;
    }
    if (changed) {
        vfs_persist();
    }

    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        if (!VFS_FDS(pid)[fd].used) {
            VFS_FDS(pid)[fd].used = 1;
            VFS_FDS(pid)[fd].fs = OA_VFS_FS_RAMFS;
            VFS_FDS(pid)[fd].node = node;
            VFS_FDS(pid)[fd].flags = flags;
            VFS_FDS(pid)[fd].offset = (flags & OA_VFS_O_APPEND)
                                        ? (long)g_nodes[node].size
                                        : 0;
            return fd;
        }
    }
    return -24;
}

long vfs_read(int pid, int fd, void *buf, unsigned long len) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return -9;
    }
    oa_vfs_fd_t *file = &VFS_FDS(pid)[fd];
    if (file->fs == OA_VFS_FS_OAFS2) {
        if (len == 0) {
            return 0;
        }
        if (!buf || file->offset < 0) {
            return -22;
        }
        long n = oafs2_read(file->node, (unsigned long)file->offset, buf, len);
        if (n > 0) {
            file->offset += n;
        }
        return n;
    }
    if (file->fs == OA_VFS_FS_FAT32 || file->fs == OA_VFS_FS_EXT2) {
        if (len == 0) {
            return 0;
        }
        if (!buf || file->offset < 0) {
            return -22;
        }
        long n = file->fs == OA_VFS_FS_FAT32
                     ? fat32_read(file->node, (unsigned long)file->offset, buf, len)
                     : ext2_read(file->node, (unsigned long)file->offset, buf, len);
        if (n > 0) {
            file->offset += n;
        }
        return n;
    }
    oa_vfs_node_t *node = &g_nodes[file->node];
    if (node->type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_WRONLY) {
        return -9;
    }
    if (!buf && len) {
        return -22;
    }
    if (file->offset < 0) {
        return -22;
    }

    unsigned long offset = (unsigned long)file->offset;
    if (offset >= node->size || len == 0) {
        return 0;
    }
    unsigned long remaining = node->size - offset;
    if (len > remaining) {
        len = remaining;
    }
    memcpy(buf, node->data + offset, len);
    file->offset += (long)len;
    return (long)len;
}

static long vfs_write_impl(int pid, int fd, const void *buf, unsigned long len);

long vfs_write(int pid, int fd, const void *buf, unsigned long len) {
    long n = vfs_write_impl(pid, fd, buf, len);
    if (n > 0 && valid_pid(pid) && fd >= OA_VFS_FD_FIRST &&
        fd < OA_VFS_MAX_FDS && VFS_FDS(pid)[fd].used) {
        vfs_cache_invalidate(VFS_FDS(pid)[fd].fs, VFS_FDS(pid)[fd].node);
    }
    return n;
}

void vfs_cache_invalidate(int fs, int node) {
    for (int i = 0; i < OA_VFS_CACHE_PAGES; i++) {
        if (g_cache[i].used && g_cache[i].fs == fs && g_cache[i].node == node) {
            pmm_release_page(g_cache[i].pa);
            g_cache[i].used = 0;
        }
    }
}

unsigned long vfs_cache_get(int pid, int fd, unsigned long offset) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return 0;
    }
    oa_vfs_fd_t *file = &VFS_FDS(pid)[fd];
    unsigned long page_index = offset / 4096UL;
    for (int i = 0; i < OA_VFS_CACHE_PAGES; i++) {
        if (g_cache[i].used && g_cache[i].fs == file->fs &&
            g_cache[i].node == file->node && g_cache[i].page == page_index) {
            g_cache[i].age = ++g_cache_age;
            pmm_retain_page(g_cache[i].pa);
            return g_cache[i].pa;
        }
    }

    void *page = pmm_alloc();
    if (!page) {
        return 0;
    }
    memset(page, 0, 4096);
    long saved = vfs_seek(pid, fd, 0, OA_VFS_SEEK_CUR);
    long size = vfs_seek(pid, fd, 0, OA_VFS_SEEK_END);
    long rc = 0;
    if (size > (long)offset) {
        vfs_seek(pid, fd, (long)offset, OA_VFS_SEEK_SET);
        unsigned long want = 4096;
        if ((unsigned long)size - offset < want) {
            want = (unsigned long)size - offset;
        }
        rc = vfs_read(pid, fd, page, want);
    }
    vfs_seek(pid, fd, saved, OA_VFS_SEEK_SET);
    if (size < 0 || rc < 0) {
        pmm_free(page);
        return 0;
    }

    int slot = -1;
    for (int i = 0; i < OA_VFS_CACHE_PAGES; i++) {
        if (!g_cache[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        slot = 0;
        for (int i = 1; i < OA_VFS_CACHE_PAGES; i++) {
            if (g_cache[i].age < g_cache[slot].age) {
                slot = i;
            }
        }
        pmm_release_page(g_cache[slot].pa);
    }
    g_cache[slot].used = 1;
    g_cache[slot].fs = file->fs;
    g_cache[slot].node = file->node;
    g_cache[slot].page = page_index;
    g_cache[slot].pa = (unsigned long)page;
    g_cache[slot].age = ++g_cache_age;
    pmm_retain_page((unsigned long)page);
    return (unsigned long)page;
}

static long vfs_write_impl(int pid, int fd, const void *buf, unsigned long len) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return -9;
    }
    oa_vfs_fd_t *file = &VFS_FDS(pid)[fd];
    if (file->fs == OA_VFS_FS_OAFS2) {
        if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_RDONLY) {
            return -9;
        }
        if (!buf && len) {
            return -22;
        }
        if (len == 0) {
            return 0;
        }
        if (file->offset < 0) {
            return -22;
        }
        oa_oafs2_stat_t st;
        if (oafs2_stat(file->node, &st) != 0) {
            return -5;
        }
        unsigned long offset = (file->flags & OA_VFS_O_APPEND)
                                   ? (unsigned long)st.size
                                   : (unsigned long)file->offset;
        long n = oafs2_write(file->node, offset, buf, len);
        if (n > 0) {
            file->offset = (long)(offset + (unsigned long)n);
        }
        return n;
    }
    if (file->fs == OA_VFS_FS_FAT32) {
        if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_RDONLY) {
            return -9;
        }
        if (!buf && len) {
            return -22;
        }
        if (len == 0) {
            return 0;
        }
        if (file->offset < 0) {
            return -22;
        }
        oa_fat32_stat_t st;
        if (fat32_stat(file->node, &st) != 0) {
            return -5;
        }
        unsigned long offset = (file->flags & OA_VFS_O_APPEND)
                                   ? (unsigned long)st.size
                                   : (unsigned long)file->offset;
        long n = fat32_write(file->node, offset, buf, len);
        if (n > 0) {
            file->offset = (long)(offset + (unsigned long)n);
        }
        return n;
    }
    if (file->fs == OA_VFS_FS_EXT2) {
        if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_RDONLY) {
            return -9;
        }
        if (!buf && len) {
            return -22;
        }
        if (len == 0) {
            return 0;
        }
        if (file->offset < 0) {
            return -22;
        }
        oa_ext2_stat_t st;
        if (ext2_stat(file->node, &st) != 0) {
            return -5;
        }
        unsigned long offset = (file->flags & OA_VFS_O_APPEND)
                                   ? (unsigned long)st.size
                                   : (unsigned long)file->offset;
        long n = ext2_write(file->node, offset, buf, len);
        if (n > 0) {
            file->offset = (long)(offset + (unsigned long)n);
        }
        return n;
    }
    oa_vfs_node_t *node = &g_nodes[file->node];
    if (node->type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_RDONLY) {
        return -9;
    }
    if (!buf && len) {
        return -22;
    }
    if (len == 0) {
        return 0;
    }

    long offset = (file->flags & OA_VFS_O_APPEND) ? (long)node->size
                                                  : file->offset;
    if (offset < 0) {
        return -22;
    }
    if ((unsigned long)offset >= OA_VFS_FILE_MAX) {
        return -28;
    }
    unsigned long space = OA_VFS_FILE_MAX - (unsigned long)offset;
    if (len > space) {
        len = space;
    }
    memcpy(node->data + offset, buf, len);
    file->offset = offset + (long)len;
    if ((unsigned long)file->offset > node->size) {
        node->size = (unsigned long)file->offset;
    }
    vfs_persist();
    return (long)len;
}

long vfs_seek(int pid, int fd, long offset, int whence) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return -9;
    }
    oa_vfs_fd_t *file = &VFS_FDS(pid)[fd];
    if (file->fs == OA_VFS_FS_OAFS2) {
        oa_oafs2_stat_t st;
        if (oafs2_stat(file->node, &st) != 0) {
            return -5;
        }
        if (st.type != OA_OAFS2_TYPE_FILE) {
            if (whence == OA_VFS_SEEK_SET && offset == 0) {
                file->offset = 0;
                return 0;
            }
            return -21;
        }
        long base;
        if (whence == OA_VFS_SEEK_SET) {
            base = 0;
        } else if (whence == OA_VFS_SEEK_CUR) {
            base = file->offset;
        } else if (whence == OA_VFS_SEEK_END) {
            base = (long)st.size;
        } else {
            return -22;
        }
        unsigned long delta = offset < 0
                                  ? (unsigned long)(-(offset + 1)) + 1
                                  : (unsigned long)offset;
        if (offset < 0) {
            if ((unsigned long)base < delta) {
                return -22;
            }
            file->offset = base - (long)delta;
        } else {
            if (delta > 0x7fffffffffffffffUL ||
                (unsigned long)base > 0x7fffffffffffffffUL - delta) {
                return -22;
            }
            file->offset = base + offset;
        }
        return file->offset;
    }
    if (file->fs == OA_VFS_FS_FAT32 || file->fs == OA_VFS_FS_EXT2) {
        unsigned int size = 0;
        int type = 0;
        if (file->fs == OA_VFS_FS_FAT32) {
            oa_fat32_stat_t st;
            if (fat32_stat(file->node, &st) != 0) {
                return -5;
            }
            size = st.size;
            type = st.type;
        } else {
            oa_ext2_stat_t st;
            if (ext2_stat(file->node, &st) != 0) {
                return -5;
            }
            size = st.size;
            type = st.type;
        }
        if (type != OA_VFS_TYPE_FILE) {
            if (whence == OA_VFS_SEEK_SET && offset == 0) {
                file->offset = 0;
                return 0;
            }
            return -21;
        }
        long base;
        if (whence == OA_VFS_SEEK_SET) {
            base = 0;
        } else if (whence == OA_VFS_SEEK_CUR) {
            base = file->offset;
        } else if (whence == OA_VFS_SEEK_END) {
            base = (long)size;
        } else {
            return -22;
        }
        unsigned long delta = offset < 0
                                  ? (unsigned long)(-(offset + 1)) + 1
                                  : (unsigned long)offset;
        if (offset < 0) {
            if ((unsigned long)base < delta) {
                return -22;
            }
            file->offset = base - (long)delta;
        } else {
            if (delta > 0x7fffffffffffffffUL ||
                (unsigned long)base > 0x7fffffffffffffffUL - delta) {
                return -22;
            }
            file->offset = base + offset;
        }
        return file->offset;
    }
    if (g_nodes[file->node].type != OA_VFS_TYPE_FILE) {
        if (whence == OA_VFS_SEEK_SET && offset == 0) {
            file->offset = 0;
            return 0;
        }
        return -21;
    }

    long base;
    if (whence == OA_VFS_SEEK_SET) {
        base = 0;
    } else if (whence == OA_VFS_SEEK_CUR) {
        base = file->offset;
    } else if (whence == OA_VFS_SEEK_END) {
        base = (long)g_nodes[file->node].size;
    } else {
        return -22;
    }

    unsigned long delta = offset < 0
                              ? (unsigned long)(-(offset + 1)) + 1
                              : (unsigned long)offset;
    if (offset < 0) {
        if ((unsigned long)base < delta) {
            return -22;
        }
        file->offset = base - (long)delta;
    } else {
        if (delta > 0x7fffffffffffffffUL ||
            (unsigned long)base > 0x7fffffffffffffffUL - delta) {
            return -22;
        }
        file->offset = base + offset;
    }
    return file->offset;
}

int vfs_close(int pid, int fd) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return -9;
    }
    VFS_FDS(pid)[fd].used = 0;
    VFS_FDS(pid)[fd].fs = OA_VFS_FS_RAMFS;
    VFS_FDS(pid)[fd].node = -1;
    VFS_FDS(pid)[fd].offset = 0;
    return 0;
}

int vfs_dup(int src_pid, int dst_pid, int fd) {
    if (!valid_pid(src_pid) || !valid_pid(dst_pid) ||
        fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(src_pid)[fd].used) {
        return -9;
    }
    for (int dst = OA_VFS_FD_FIRST; dst < OA_VFS_MAX_FDS; dst++) {
        if (!VFS_FDS(dst_pid)[dst].used) {
            VFS_FDS(dst_pid)[dst] = VFS_FDS(src_pid)[fd];
            return dst;
        }
    }
    return -24;
}

int vfs_dup2(int pid, int src, int dst) {
    if (!valid_pid(pid) || src < OA_VFS_FD_FIRST || src >= OA_VFS_MAX_FDS ||
        dst < OA_VFS_FD_FIRST || dst >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[src].used) {
        return -9;
    }
    if (src == dst) {
        return dst;
    }
    if (VFS_FDS(pid)[dst].used) {
        vfs_close(pid, dst);
    }
    VFS_FDS(pid)[dst] = VFS_FDS(pid)[src];
    return dst;
}

int vfs_fd_valid(int pid, int fd) {
    return valid_pid(pid) && fd >= OA_VFS_FD_FIRST && fd < OA_VFS_MAX_FDS &&
           VFS_FDS(pid)[fd].used;
}

int vfs_copy_cwd(int src_pid, int dst_pid) {
    if (!valid_pid(src_pid) || !valid_pid(dst_pid)) {
        return -22;
    }
    for (int i = 0; i < OA_VFS_PATH_MAX; i++) {
        VFS_CWD(dst_pid)[i] = VFS_CWD(src_pid)[i];
    }
    return 0;
}

int vfs_process_cleanup(int pid) {
    if (!valid_pid(pid)) {
        return -22;
    }
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        VFS_FDS(pid)[fd].used = 0;
        VFS_FDS(pid)[fd].fs = OA_VFS_FS_RAMFS;
        VFS_FDS(pid)[fd].node = -1;
        VFS_FDS(pid)[fd].offset = 0;
    }
    VFS_CWD(pid)[0] = '/';
    VFS_CWD(pid)[1] = 0;
    return 0;
}

long vfs_readdir(int pid, int fd, oa_vfs_dirent_t *out) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return -9;
    }
    if (!out) {
        return -22;
    }
    oa_vfs_fd_t *file = &VFS_FDS(pid)[fd];
    if (file->fs == OA_VFS_FS_OAFS2) {
        if (file->offset < 0) {
            return -22;
        }
        oa_oafs2_dirent_t de;
        long rc = oafs2_readdir(file->node, (unsigned long)file->offset, &de);
        if (rc <= 0) {
            return rc;
        }
        out->type = de.type;
        int i = 0;
        while (i < OA_VFS_NAME_MAX && de.name[i]) {
            out->name[i] = de.name[i];
            i++;
        }
        out->name[i] = 0;
        file->offset++;
        return 1;
    }
    if (file->fs == OA_VFS_FS_FAT32 || file->fs == OA_VFS_FS_EXT2) {
        if (file->offset < 0) {
            return -22;
        }
        const char *name = 0;
        int type = 0;
        long rc;
        if (file->fs == OA_VFS_FS_FAT32) {
            oa_fat32_dirent_t de;
            rc = fat32_readdir(file->node, (unsigned long)file->offset, &de);
            if (rc > 0) {
                type = de.type;
                name = de.name;
            }
        } else {
            oa_ext2_dirent_t de;
            rc = ext2_readdir(file->node, (unsigned long)file->offset, &de);
            if (rc > 0) {
                type = de.type;
                name = de.name;
            }
        }
        if (rc <= 0) {
            return rc;
        }
        out->type = type;
        int i = 0;
        while (i < OA_VFS_NAME_MAX && name[i]) {
            out->name[i] = name[i];
            i++;
        }
        out->name[i] = 0;
        file->offset++;
        return 1;
    }
    oa_vfs_node_t *dir = &g_nodes[file->node];
    if (dir->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (file->offset < 0) {
        return -22;
    }

    unsigned long skip = (unsigned long)file->offset;
    int child = dir->first_child;
    while (child >= 0 && skip > 0) {
        child = g_nodes[child].next_sibling;
        skip--;
    }
    if (child < 0) {
        return 0;
    }
    out->type = g_nodes[child].type;
    int rc = copy_name(out->name, g_nodes[child].name);
    if (rc < 0) {
        return rc;
    }
    file->offset++;
    return 1;
}

int vfs_mkdir(int pid, const char *path) {
    if (!valid_pid(pid)) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    int mfs = 0;
    const char *rel = 0;
    if (mount_lookup(abspath, &mfs, &rel)) {
        if (mfs == OA_VFS_FS_OAFS2) {
            int parent = -1;
            char name[OA_OAFS2_NAME_MAX + 1];
            int rc = oafs2_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            int ino = 0;
            return oafs2_mkdir(parent, name, &ino);
        }
        if (mfs == OA_VFS_FS_FAT32) {
            int parent = -1;
            char name[OA_FAT32_NAME_MAX + 1];
            int rc = fat32_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            int handle = fat32_mkdir(parent, name);
            return handle < 0 ? handle : 0;
        }
        if (mfs == OA_VFS_FS_EXT2) {
            int parent = -1;
            char name[OA_EXT2_NAME_MAX + 1];
            int rc = ext2_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            int ino = ext2_mkdir(parent, name);
            return ino < 0 ? ino : 0;
        }
        return -30;
    }
    int parent = -1;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent(0, abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -17;
    }
    if (find_child(parent, leaf) >= 0) {
        return -17;
    }
    int node = create_node(parent, leaf, OA_VFS_TYPE_DIR);
    if (node < 0) {
        return node;
    }
    vfs_persist();
    return 0;
}

int vfs_unlink(int pid, const char *path) {
    if (!valid_pid(pid)) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    int mfs = 0;
    const char *rel = 0;
    if (mount_lookup(abspath, &mfs, &rel)) {
        if (mfs == OA_VFS_FS_OAFS2) {
            int parent = -1;
            char name[OA_OAFS2_NAME_MAX + 1];
            int rc = oafs2_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            return oafs2_unlink(parent, name);
        }
        if (mfs == OA_VFS_FS_FAT32) {
            int parent = -1;
            char name[OA_FAT32_NAME_MAX + 1];
            int rc = fat32_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            return fat32_unlink(parent, name);
        }
        if (mfs == OA_VFS_FS_EXT2) {
            int parent = -1;
            char name[OA_EXT2_NAME_MAX + 1];
            int rc = ext2_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            return ext2_unlink(parent, name);
        }
        return -30;
    }
    int parent = -1;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent(0, abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -21;
    }
    int node = find_child(parent, leaf);
    if (node < 0) {
        return -2;
    }
    if (g_nodes[node].type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    unlink_node(parent, node);
    vfs_persist();
    return 0;
}

int vfs_rmdir(int pid, const char *path) {
    if (!valid_pid(pid)) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    int mfs = 0;
    const char *rel = 0;
    if (mount_lookup(abspath, &mfs, &rel)) {
        if (mfs == OA_VFS_FS_OAFS2) {
            int parent = -1;
            char name[OA_OAFS2_NAME_MAX + 1];
            int rc = oafs2_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            return oafs2_rmdir(parent, name);
        }
        if (mfs == OA_VFS_FS_FAT32) {
            int parent = -1;
            char name[OA_FAT32_NAME_MAX + 1];
            int rc = fat32_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            return fat32_rmdir(parent, name);
        }
        if (mfs == OA_VFS_FS_EXT2) {
            int parent = -1;
            char name[OA_EXT2_NAME_MAX + 1];
            int rc = ext2_lookup_parent(rel, &parent, name, sizeof(name));
            if (rc < 0) {
                return rc;
            }
            return ext2_rmdir(parent, name);
        }
        return -30;
    }
    int parent = -1;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent(0, abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -22;
    }
    int node = find_child(parent, leaf);
    if (node < 0) {
        return -2;
    }
    if (g_nodes[node].type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (g_nodes[node].first_child >= 0) {
        return -39;
    }
    if (path_is_cwd_prefix(abspath)) {
        return -16;
    }
    unlink_node(parent, node);
    vfs_persist();
    return 0;
}

int vfs_stat(int pid, const char *path, oa_vfs_stat_t *out) {
    if (!valid_pid(pid)) {
        return -22;
    }
    if (!out) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    int mfs = 0;
    const char *rel = 0;
    if (mount_lookup(abspath, &mfs, &rel)) {
        if (mfs == OA_VFS_FS_OAFS2) {
            int ino = oafs2_lookup(rel);
            if (ino < 0) {
                return -2;
            }
            oa_oafs2_stat_t st;
            int rc = oafs2_stat(ino, &st);
            if (rc < 0) {
                return rc;
            }
            out->type = st.type;
            out->size = st.size;
            return 0;
        }
        if (mfs == OA_VFS_FS_FAT32) {
            int handle = fat32_lookup(rel);
            if (handle < 0) {
                return handle;
            }
            oa_fat32_stat_t st;
            if (fat32_stat(handle, &st) != 0) {
                return -5;
            }
            out->type = st.type;
            out->size = st.size;
            return 0;
        }
        if (mfs == OA_VFS_FS_EXT2) {
            int ino = ext2_lookup(rel);
            if (ino < 0) {
                return ino;
            }
            oa_ext2_stat_t st;
            if (ext2_stat(ino, &st) != 0) {
                return -5;
            }
            out->type = st.type;
            out->size = st.size;
            return 0;
        }
    }
    int node = resolve_node(0, abspath);
    if (node < 0) {
        return node;
    }
    out->type = g_nodes[node].type;
    out->size = g_nodes[node].size;
    return 0;
}

int vfs_fstat(int pid, int fd, oa_vfs_stat_t *out) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !out) {
        return -9;
    }
    oa_vfs_fd_t *file = &VFS_FDS(pid)[fd];
    if (file->fs == OA_VFS_FS_OAFS2) {
        oa_oafs2_stat_t st;
        if (oafs2_stat(file->node, &st) != 0) {
            return -5;
        }
        out->type = st.type;
        out->size = st.size;
        return 0;
    }
    if (file->fs == OA_VFS_FS_FAT32) {
        oa_fat32_stat_t st;
        if (fat32_stat(file->node, &st) != 0) {
            return -5;
        }
        out->type = st.type;
        out->size = st.size;
        return 0;
    }
    if (file->fs == OA_VFS_FS_EXT2) {
        oa_ext2_stat_t st;
        if (ext2_stat(file->node, &st) != 0) {
            return -5;
        }
        out->type = st.type;
        out->size = st.size;
        return 0;
    }
    out->type = g_nodes[file->node].type;
    out->size = g_nodes[file->node].size;
    return 0;
}

int vfs_chdir(int pid, const char *path) {
    if (!valid_pid(pid)) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    int mfs = 0;
    const char *rel = 0;
    if (mount_lookup(abspath, &mfs, &rel)) {
        int type = 0;
        if (mfs == OA_VFS_FS_OAFS2) {
            int ino = oafs2_lookup(rel);
            if (ino < 0) {
                return ino;
            }
            oa_oafs2_stat_t st;
            int rc = oafs2_stat(ino, &st);
            if (rc < 0) {
                return rc;
            }
            type = st.type;
        } else if (mfs == OA_VFS_FS_FAT32) {
            int handle = fat32_lookup(rel);
            if (handle < 0) {
                return handle;
            }
            oa_fat32_stat_t st;
            if (fat32_stat(handle, &st) != 0) {
                return -5;
            }
            type = st.type;
        } else if (mfs == OA_VFS_FS_EXT2) {
            int ino = ext2_lookup(rel);
            if (ino < 0) {
                return ino;
            }
            oa_ext2_stat_t st;
            if (ext2_stat(ino, &st) != 0) {
                return -5;
            }
            type = st.type;
        } else {
            return -22;
        }
        if (type != OA_VFS_TYPE_DIR) {
            return -20;
        }
        unsigned long n = text_len(abspath);
        memcpy(VFS_CWD(pid), abspath, n + 1);
        return 0;
    }
    int node = resolve_node(0, abspath);
    if (node < 0) {
        return node;
    }
    if (g_nodes[node].type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    unsigned long n = text_len(abspath);
    memcpy(VFS_CWD(pid), abspath, n + 1);
    return 0;
}

int vfs_getcwd(int pid, char *buf, unsigned long len) {
    if (!valid_pid(pid) || !buf || len == 0) {
        return -22;
    }
    unsigned long n = text_len(VFS_CWD(pid));
    if (n + 1 > len) {
        return -34;
    }
    memcpy(buf, VFS_CWD(pid), n + 1);
    return 0;
}
