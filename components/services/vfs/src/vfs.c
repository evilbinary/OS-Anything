/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 *
 * Generic virtual filesystem core.
 *
 * The namespace is built from vfs_node_t handles.  Each handle carries a
 * vfs_node_ops_t implementation, so the ramfs tree, a mounted OA-FS/FAT32/
 * ext2 root and every directory below it are traversed by the same lookup,
 * create, read, write, readdir and stat dispatch.  Disk filesystem adapters
 * live in vfs_backends.c and register their root nodes here.
 */

#include "vfs.h"
#include "vfs_internal.h"
#include "runtime.h"
#include "string.h"

__attribute__((weak)) int vfs_backend_store_init(void) {
    return -1;
}

__attribute__((weak)) long vfs_backend_store_load(void *buf,
                                                   unsigned long len) {
    (void)buf;
    (void)len;
    return -1;
}

__attribute__((weak)) int vfs_backend_store_save(const void *buf,
                                                  unsigned long len) {
    (void)buf;
    (void)len;
    return -1;
}

__attribute__((weak)) int vfs_backend_mount_all(void) {
    return 0;
}

__attribute__((weak)) int vfs_backend_mount_ready(void) {
    return 1;
}

static int vfs_streq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

#define OA_VFS_PERSIST_NODES 24
#define OA_VFS_MAX_NODES 1024
#define OA_VFS_PID_BUCKETS 64
#define OA_VFS_CACHE_PAGES 32
#define OA_VFS_VOLATILE_FILE_MAX (4UL * 1024UL * 1024UL)

#define OA_VFS_SNAPSHOT_MAGIC 0x31534656U
#define OA_VFS_SNAPSHOT_VERSION 5U

#define OA_VFS_MODE_FILE 0644U
#define OA_VFS_MODE_DIR 0755U
#define OA_VFS_MODE_SYMLINK 0777U

typedef struct {
    int used;
    int type;
    int parent;
    int first_child;
    int next_sibling;
    unsigned long size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    int link_target;
    char name[OA_VFS_NAME_MAX + 1];
    unsigned char data[OA_VFS_FILE_MAX];
} oa_vfs_snapshot_node_t;

typedef struct {
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} oa_vfs_snapshot_time_t;

typedef struct {
    unsigned int magic;
    unsigned int version;
    unsigned int nodes;
    unsigned int reserved;
    oa_vfs_snapshot_node_t data[OA_VFS_PERSIST_NODES];
    /* Appended after the v5 node array so older OAFS snapshots remain
     * readable; zero timestamps from old snapshots are initialized on load. */
    oa_vfs_snapshot_time_t times[OA_VFS_PERSIST_NODES];
} oa_vfs_snapshot_t;

typedef struct oa_vfs_ofd {
    int refs;
    vfs_node_t node;
    int flags;
    int wbuf_slot; /* 1..OA_VFS_WRITEBUFS, 0 = none */
    long offset;
    unsigned long wbuf_off;
    unsigned long wbuf_len;
} oa_vfs_ofd_t;

typedef struct {
    int used;
    oa_vfs_ofd_t *ofd;
} oa_vfs_fd_t;

typedef struct oa_vfs_proc {
    int pid;
    oa_vfs_fd_t fds[OA_VFS_MAX_FDS];
    char cwd[OA_VFS_PATH_MAX];
    struct oa_vfs_proc *next;
} oa_vfs_proc_t;

typedef char oa_vfs_proc_size_check[(sizeof(oa_vfs_proc_t) <= 4096) ? 1 : -1];

#define OA_VFS_WRITEBUFS 4
#define OA_VFS_WRITEBUF_SIZE 4096

typedef struct {
    int used;
    int fs;
    int node;
    unsigned long page;
    unsigned long pa;
    unsigned long age;
} oa_vfs_cache_t;

typedef struct {
    int used;
    int type;
    int parent;
    int first_child;
    int next_sibling;
    unsigned long size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    int link_target;
    char name[OA_VFS_NAME_MAX + 1];
    unsigned char *data;
    unsigned long data_cap;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
    int volatile_node;
    int unlinked;
    vfs_node_t node;
} vfs_ramfs_node_t;

__attribute__((weak)) unsigned long long timer_ticks(void);
__attribute__((weak)) unsigned int timer_freq(void);
#if defined(__GNUC__) || defined(__clang__)
extern long long oa_clock_ms_for(int clockid) __attribute__((weak));
#endif

static unsigned long vfs_now_sec(void) {
#if defined(__GNUC__) || defined(__clang__)
    if (oa_clock_ms_for) {
        long long ms = oa_clock_ms_for(0);
        if (ms > 0) {
            return (unsigned long)(ms / 1000);
        }
    }
#endif
    unsigned long long ticks = timer_ticks ? timer_ticks() : 0;
    unsigned int freq = timer_freq ? timer_freq() : 0;
    if (freq == 0) {
        freq = 100;
    }
    return (unsigned long)(ticks / freq);
}

static oa_runtime_t *g_rt;
static const oa_mem_ops_t *g_mem_ops;
static void *g_mem_ctx;

static vfs_ramfs_node_t *g_nodes[OA_VFS_MAX_NODES];
static oa_vfs_proc_t *g_procs[OA_VFS_PID_BUCKETS];
static oa_vfs_cache_t g_cache[OA_VFS_CACHE_PAGES];
static unsigned long g_cache_age;
static oa_vfs_snapshot_t g_snapshot;
static int g_persist;
static unsigned int g_caller_uid;

static const vfs_node_ops_t g_ramfs_ops;
static int vfs_persist(void);

static unsigned char g_writebuf[OA_VFS_WRITEBUFS][OA_VFS_WRITEBUF_SIZE]
    __attribute__((aligned(16)));
static unsigned char g_writebuf_used[OA_VFS_WRITEBUFS];
static int g_writebuf_active;

static void *vfs_alloc(unsigned long size, unsigned long align) {
    void *mem = 0;
    if (!g_mem_ops || !g_mem_ops->alloc) {
        return 0;
    }
    if (g_mem_ops->alloc(g_mem_ctx, size, align, OA_ALLOC_ZERO, &mem) !=
        OA_OK) {
        return 0;
    }
    return mem;
}

static void vfs_free(void *ptr) {
    if (ptr && g_mem_ops && g_mem_ops->free) {
        g_mem_ops->free(g_mem_ctx, ptr);
    }
}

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
    oa_vfs_proc_t *p = (oa_vfs_proc_t *)vfs_alloc(4096, 4096);
    if (!p) {
        return 0;
    }
    memset(p, 0, 4096);
    p->pid = pid;
    p->cwd[0] = '/';
    p->cwd[1] = 0;
    p->next = g_procs[bucket];
    g_procs[bucket] = p;
    return p;
}

#define VFS_FDS(pid) (vfs_proc((pid), 1)->fds)
#define VFS_CWD(pid) (vfs_proc((pid), 1)->cwd)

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
    return vfs_streq(a, b);
}

void vfs_set_caller_uid(unsigned int uid) {
    g_caller_uid = uid;
}

unsigned int vfs_caller_uid(void) {
    return g_caller_uid;
}

int vfs_perm(unsigned int caller_uid, const oa_vfs_stat_t *st,
             unsigned int want) {
    if (!st) {
        return -22;
    }
    if (caller_uid == 0 || (want & OA_VFS_PERM_RWX) == 0) {
        return 0;
    }
    unsigned int bits;
    if (st->uid == caller_uid) {
        bits = (st->mode >> 6) & OA_VFS_PERM_RWX;
    } else {
        /* Group is intentionally not implemented in phase 1. */
        bits = st->mode & OA_VFS_PERM_RWX;
    }
    if ((bits & (want & OA_VFS_PERM_RWX)) ==
        (want & OA_VFS_PERM_RWX)) {
        return 0;
    }
    return -13;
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

static vfs_ramfs_node_t *ramfs_get(int index) {
    if (index < 0 || index >= OA_VFS_MAX_NODES) {
        return 0;
    }
    return g_nodes[index];
}

static unsigned long ramfs_file_max(const vfs_ramfs_node_t *entry) {
    return entry && entry->volatile_node ? OA_VFS_VOLATILE_FILE_MAX
                                         : OA_VFS_FILE_MAX;
}

static void ramfs_release_data(vfs_ramfs_node_t *entry) {
    if (!entry) {
        return;
    }
    if (entry->data) {
        vfs_free(entry->data);
        entry->data = 0;
    }
    entry->data_cap = 0;
}

static int ramfs_reserve(vfs_ramfs_node_t *entry, unsigned long need) {
    if (!entry) {
        return -22;
    }
    unsigned long limit = ramfs_file_max(entry);
    if (need > limit) {
        return -28;
    }
    if (need <= entry->data_cap) {
        return 0;
    }
    unsigned long cap = entry->data_cap ? entry->data_cap : 128UL;
    while (cap < need) {
        if (cap > limit / 2UL) {
            cap = limit;
            break;
        }
        cap *= 2UL;
    }
    if (cap > limit) {
        cap = limit;
    }
    unsigned char *buf = (unsigned char *)vfs_alloc(cap, 8);
    if (!buf) {
        return -28;
    }
    if (entry->data && entry->size > 0) {
        unsigned long copy = entry->size < cap ? entry->size : cap;
        memcpy(buf, entry->data, copy);
    }
    if (entry->data) {
        vfs_free(entry->data);
    }
    entry->data = buf;
    entry->data_cap = cap;
    return 0;
}

static void ramfs_persist_if(const vfs_ramfs_node_t *entry) {
    if (entry && !entry->volatile_node) {
        vfs_persist();
    }
}

static vfs_ramfs_node_t *ramfs_data_entry(int index) {
    vfs_ramfs_node_t *entry = ramfs_get(index);
    for (int depth = 0; entry && entry->used && entry->link_target >= 0 &&
                        depth < 8;
         depth++) {
        vfs_ramfs_node_t *target = ramfs_get(entry->link_target);
        if (!target || !target->used) {
            break;
        }
        entry = target;
    }
    return entry;
}

static int ramfs_data_index(int index) {
    vfs_ramfs_node_t *entry = ramfs_get(index);
    int cur = index;
    for (int depth = 0; entry && entry->used && entry->link_target >= 0 &&
                        depth < 8;
         depth++) {
        vfs_ramfs_node_t *target = ramfs_get(entry->link_target);
        if (!target || !target->used) {
            break;
        }
        cur = entry->link_target;
        entry = target;
    }
    return cur;
}

static int vfs_cache_node_id(int fs, int node) {
    if (fs == OA_VFS_FS_RAMFS) {
        return ramfs_data_index(node);
    }
    return node;
}

static int ramfs_abspath(int index, char *out, unsigned long len) {
    vfs_ramfs_node_t *entry = ramfs_get(index);
    if (!entry || !entry->used || !out || len < 2) {
        return -22;
    }
    if (entry->parent < 0) {
        out[0] = '/';
        out[1] = 0;
        return 0;
    }
    char parent[OA_VFS_PATH_MAX];
    int rc = ramfs_abspath(entry->parent, parent, sizeof(parent));
    if (rc < 0) {
        return rc;
    }
    unsigned long pn = text_len(parent);
    unsigned long nn = text_len(entry->name);
    int need_slash = !(pn == 1 && parent[0] == '/');
    if (pn + (need_slash ? 1UL : 0UL) + nn + 1 > len) {
        return -36;
    }
    memcpy(out, parent, pn);
    unsigned long pos = pn;
    if (need_slash) {
        out[pos++] = '/';
    }
    memcpy(out + pos, entry->name, nn);
    out[pos + nn] = 0;
    return 0;
}

static void ramfs_node_handle(int index, vfs_node_t *out) {
    vfs_ramfs_node_t *entry = ramfs_get(index);
    if (!entry || !out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->ops = &g_ramfs_ops;
    out->fs = OA_VFS_FS_RAMFS;
    out->id = index;
    out->type = entry->type;
}

static int ramfs_prepare(void) {
    for (int i = 0; i < OA_VFS_MAX_NODES; i++) {
        if (!g_nodes[i]) {
            g_nodes[i] =
                (vfs_ramfs_node_t *)vfs_alloc(sizeof(vfs_ramfs_node_t), 8);
            if (!g_nodes[i]) {
                return -28;
            }
        } else {
            ramfs_release_data(g_nodes[i]);
        }
        memset(g_nodes[i], 0, sizeof(vfs_ramfs_node_t));
        g_nodes[i]->link_target = -1;
        ramfs_node_handle(i, &g_nodes[i]->node);
    }
    return 0;
}

static int ramfs_find_child(int parent, const char *name) {
    vfs_ramfs_node_t *dir = ramfs_get(parent);
    if (!dir) {
        return -1;
    }
    for (int child = dir->first_child; child >= 0;
         child = g_nodes[child]->next_sibling) {
        if (oa_streq(g_nodes[child]->name, name)) {
            return child;
        }
    }
    return -1;
}

static int ramfs_alloc_node(int volatile_node) {
    int start = volatile_node ? OA_VFS_PERSIST_NODES : 1;
    int end = volatile_node ? OA_VFS_MAX_NODES : OA_VFS_PERSIST_NODES;
    for (int i = start; i < end; i++) {
        if (!g_nodes[i]->used) {
            return i;
        }
    }
    if (!volatile_node) {
        for (int i = OA_VFS_PERSIST_NODES; i < OA_VFS_MAX_NODES; i++) {
            if (!g_nodes[i]->used) {
                return i;
            }
        }
    }
    return -28;
}

static int ramfs_create_node(int parent, const char *name, int type,
                             vfs_node_t *out) {
    vfs_ramfs_node_t *dir = ramfs_get(parent);
    if (!dir || !dir->used || dir->type != OA_VFS_TYPE_DIR || !name ||
        !name[0]) {
        return -22;
    }
    int node = ramfs_alloc_node(dir->volatile_node);
    if (node < 0) {
        return node;
    }
    vfs_ramfs_node_t *entry = g_nodes[node];
    memset(entry, 0, sizeof(*entry));
    entry->link_target = -1;
    int rc = copy_name(entry->name, name);
    if (rc < 0) {
        return rc;
    }
    entry->used = 1;
    entry->type = type;
    entry->parent = parent;
    entry->first_child = -1;
    entry->next_sibling = dir->first_child;
    entry->size = 0;
    entry->mode = type == OA_VFS_TYPE_DIR
                      ? OA_VFS_MODE_DIR
                      : (type == OA_VFS_TYPE_SYMLINK ? OA_VFS_MODE_SYMLINK
                                                     : OA_VFS_MODE_FILE);
    entry->uid = g_caller_uid;
    entry->gid = 0;
    entry->atime = vfs_now_sec();
    entry->mtime = entry->atime;
    entry->ctime = entry->atime;
    entry->volatile_node = dir->volatile_node;
    ramfs_node_handle(node, &entry->node);
    dir->first_child = node;
    if (out) {
        *out = entry->node;
    }
    return node;
}

int vfs_node_has_open_refs(const vfs_node_t *node) {
    if (!node) {
        return 0;
    }
    for (int b = 0; b < OA_VFS_PID_BUCKETS; b++) {
        for (oa_vfs_proc_t *p = g_procs[b]; p; p = p->next) {
            for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
                if (!p->fds[fd].used || !p->fds[fd].ofd) {
                    continue;
                }
                const vfs_node_t *open = &p->fds[fd].ofd->node;
                if (open->fs == node->fs && open->id == node->id) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

static int ramfs_node_closed(vfs_node_t *node) {
    if (!node) {
        return -22;
    }
    vfs_ramfs_node_t *entry = ramfs_get(node->id);
    if (!entry || !entry->used || !entry->unlinked ||
        vfs_node_has_open_refs(node)) {
        return 0;
    }
    vfs_cache_invalidate(OA_VFS_FS_RAMFS, node->id);
    ramfs_release_data(entry);
    entry->used = 0;
    entry->unlinked = 0;
    entry->parent = -1;
    entry->first_child = -1;
    entry->next_sibling = -1;
    entry->size = 0;
    return 0;
}

static void ramfs_unlink_node(int parent, int node) {
    vfs_ramfs_node_t *dir = ramfs_get(parent);
    vfs_ramfs_node_t *entry = ramfs_get(node);
    if (!dir || !entry) {
        return;
    }
    int link = dir->first_child;
    int prev = -1;
    while (link >= 0) {
        if (link == node) {
            if (prev < 0) {
                dir->first_child = entry->next_sibling;
            } else {
                g_nodes[prev]->next_sibling = entry->next_sibling;
            }
            break;
        }
        prev = link;
        link = g_nodes[link]->next_sibling;
    }
    int has_open_refs = vfs_node_has_open_refs(&entry->node);
    int heir = -1;
    if (!has_open_refs && entry->link_target < 0 &&
        entry->type == OA_VFS_TYPE_FILE) {
        for (int i = 1; i < OA_VFS_MAX_NODES; i++) {
            if (g_nodes[i] && g_nodes[i]->used && i != node &&
                g_nodes[i]->link_target == node) {
                heir = i;
                break;
            }
        }
    }
    if (heir > 0) {
        vfs_ramfs_node_t *heir_entry = g_nodes[heir];
        g_nodes[heir]->link_target = -1;
        g_nodes[heir]->type = entry->type;
        g_nodes[heir]->size = entry->size;
        g_nodes[heir]->mode = entry->mode;
        g_nodes[heir]->uid = entry->uid;
        g_nodes[heir]->gid = entry->gid;
        g_nodes[heir]->volatile_node = entry->volatile_node;
        ramfs_release_data(heir_entry);
        heir_entry->data = entry->data;
        heir_entry->data_cap = entry->data_cap;
        entry->data = 0;
        entry->data_cap = 0;
        for (int i = 1; i < OA_VFS_MAX_NODES; i++) {
            if (g_nodes[i] && g_nodes[i]->used && i != node &&
                i != heir && g_nodes[i]->link_target == node) {
                g_nodes[i]->link_target = heir;
            }
        }
    }
    if (has_open_refs) {
        entry->unlinked = 1;
        entry->parent = -1;
        entry->first_child = -1;
        entry->next_sibling = -1;
        entry->name[0] = 0;
        return;
    }
    vfs_cache_invalidate(OA_VFS_FS_RAMFS, node);
    ramfs_release_data(entry);
    entry->volatile_node = 0;
    entry->used = 0;
    entry->unlinked = 0;
    entry->parent = -1;
    entry->first_child = -1;
    entry->next_sibling = -1;
    entry->size = 0;
}

static int ramfs_bind_mount(int index, const vfs_node_t *root) {
    vfs_ramfs_node_t *entry = ramfs_get(index);
    if (!entry || !entry->used || entry->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    entry->node = *root;
    return 0;
}

static int ramfs_lookup(vfs_node_t *dir, const char *name, vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out) {
        return -22;
    }
    vfs_ramfs_node_t *entry = ramfs_get(dir->id);
    if (!entry || !entry->used) {
        return -2;
    }
    if (entry->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    int child = ramfs_find_child(dir->id, name);
    if (child < 0) {
        return -2;
    }
    *out = g_nodes[child]->node;
    return 0;
}

static int ramfs_create(vfs_node_t *dir, const char *name, int type,
                        vfs_node_t *out) {
    int node = ramfs_create_node(dir->id, name, type, out);
    if (node < 0) {
        return node;
    }
    ramfs_persist_if(g_nodes[node]);
    return 0;
}

static int ramfs_unlink(vfs_node_t *dir, const char *name) {
    int node = ramfs_find_child(dir->id, name);
    if (node < 0) {
        return -2;
    }
    if (g_nodes[node]->node.ops != &g_ramfs_ops) {
        return -22;
    }
    if (g_nodes[node]->type != OA_VFS_TYPE_FILE &&
        g_nodes[node]->type != OA_VFS_TYPE_SYMLINK) {
        return -21;
    }
    int volatile_node = g_nodes[node]->volatile_node;
    ramfs_unlink_node(dir->id, node);
    if (!volatile_node) {
        vfs_persist();
    }
    return 0;
}

static int ramfs_rmdir(vfs_node_t *dir, const char *name) {
    int node = ramfs_find_child(dir->id, name);
    if (node < 0) {
        return -2;
    }
    if (g_nodes[node]->node.ops != &g_ramfs_ops) {
        return -22;
    }
    if (g_nodes[node]->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (g_nodes[node]->first_child >= 0) {
        return -39;
    }
    int volatile_node = g_nodes[node]->volatile_node;
    ramfs_unlink_node(dir->id, node);
    if (!volatile_node) {
        vfs_persist();
    }
    return 0;
}

static long ramfs_read(vfs_node_t *node, unsigned long offset, void *buf,
                       unsigned long len) {
    vfs_ramfs_node_t *entry = ramfs_data_entry(node->id);
    if (!entry || !entry->used) {
        return -2;
    }
    if (entry->type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    if (!buf && len) {
        return -22;
    }
    if (offset >= entry->size || len == 0) {
        return 0;
    }
    unsigned long remaining = entry->size - offset;
    if (len > remaining) {
        len = remaining;
    }
    if (!entry->data) {
        return -5;
    }
    memcpy(buf, entry->data + offset, len);
    entry->atime = vfs_now_sec();
    return (long)len;
}

static long ramfs_write(vfs_node_t *node, unsigned long offset, const void *buf,
                        unsigned long len) {
    vfs_ramfs_node_t *entry = ramfs_data_entry(node->id);
    if (!entry || !entry->used) {
        return -2;
    }
    if (entry->type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    if (!buf && len) {
        return -22;
    }
    if (len == 0) {
        return 0;
    }
    unsigned long limit = ramfs_file_max(entry);
    if (offset >= limit) {
        return -28;
    }
    unsigned long space = limit - offset;
    if (len > space) {
        len = space;
    }
    int rc = ramfs_reserve(entry, offset + len);
    if (rc < 0) {
        return rc;
    }
    memcpy(entry->data + offset, buf, len);
    if (offset + len > entry->size) {
        entry->size = offset + len;
    }
    unsigned long now = vfs_now_sec();
    entry->mtime = now;
    entry->ctime = now;
    ramfs_persist_if(entry);
    return (long)len;
}

static int ramfs_truncate(vfs_node_t *node, unsigned long size) {
    vfs_ramfs_node_t *entry = ramfs_data_entry(node->id);
    if (!entry || !entry->used) {
        return -2;
    }
    if (entry->type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    unsigned long limit = ramfs_file_max(entry);
    if (size > limit) {
        size = limit;
    }
    if (size > 0) {
        int rc = ramfs_reserve(entry, size);
        if (rc < 0) {
            return rc;
        }
        if (size > entry->size) {
            memset(entry->data + entry->size, 0, size - entry->size);
        }
    }
    entry->size = size;
    unsigned long now = vfs_now_sec();
    entry->mtime = now;
    entry->ctime = now;
    ramfs_persist_if(entry);
    return 0;
}

static int ramfs_stat(vfs_node_t *node, oa_vfs_stat_t *out) {
    vfs_ramfs_node_t *raw = ramfs_get(node->id);
    if (!raw || !raw->used || !out) {
        return -2;
    }
    vfs_ramfs_node_t *entry = ramfs_data_entry(node->id);
    if (!entry || !entry->used) {
        return -2;
    }
    out->type = raw->type == OA_VFS_TYPE_SYMLINK ? OA_VFS_TYPE_SYMLINK
                                                 : entry->type;
    out->size = entry->size;
    vfs_ramfs_node_t *meta =
        raw->type == OA_VFS_TYPE_SYMLINK ? raw : entry;
    out->mode = meta->mode;
    out->uid = meta->uid;
    out->gid = meta->gid;
    out->ino = (unsigned long)vfs_cache_node_id(OA_VFS_FS_RAMFS, node->id) + 1UL;
    out->atime = meta->atime;
    out->mtime = meta->mtime;
    out->ctime = meta->ctime;
    return 0;
}

static long ramfs_readdir(vfs_node_t *node, unsigned long index,
                          oa_vfs_dirent_t *out) {
    vfs_ramfs_node_t *dir = ramfs_get(node->id);
    if (!dir || !dir->used) {
        return -2;
    }
    if (dir->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (!out) {
        return -22;
    }
    int child = dir->first_child;
    while (child >= 0 && index > 0) {
        child = g_nodes[child]->next_sibling;
        index--;
    }
    if (child < 0) {
        return 0;
    }
    out->type = g_nodes[child]->type;
    int rc = copy_name(out->name, g_nodes[child]->name);
    return rc < 0 ? rc : 1;
}

static int ramfs_op_chmod(vfs_node_t *node, unsigned int mode) {
    if (!node) {
        return -22;
    }
    vfs_ramfs_node_t *entry = ramfs_data_entry(node->id);
    if (!entry || !entry->used) {
        return -2;
    }
    entry->mode = mode & 07777U;
    ramfs_persist_if(entry);
    return 0;
}

static int ramfs_op_chown(vfs_node_t *node, int uid, int gid, int follow) {
    if (!node) {
        return -22;
    }
    vfs_ramfs_node_t *entry = follow ? ramfs_data_entry(node->id)
                                     : ramfs_get(node->id);
    if (!entry || !entry->used) {
        return -2;
    }
    if (uid != -1) {
        entry->uid = (unsigned int)uid;
    }
    if (gid != -1) {
        entry->gid = (unsigned int)gid;
    }
    ramfs_persist_if(entry);
    return 0;
}

static const vfs_node_ops_t g_ramfs_ops = {
    .lookup = ramfs_lookup,
    .create = ramfs_create,
    .unlink = ramfs_unlink,
    .rmdir = ramfs_rmdir,
    .read = ramfs_read,
    .write = ramfs_write,
    .truncate = ramfs_truncate,
    .stat = ramfs_stat,
    .readdir = ramfs_readdir,
    .chmod = ramfs_op_chmod,
    .chown = ramfs_op_chown,
    .closed = ramfs_node_closed,
};

static int snapshot_node_valid(const oa_vfs_snapshot_node_t *node) {
    if (!node->used) {
        return 1;
    }
    if (node->type != OA_VFS_TYPE_FILE && node->type != OA_VFS_TYPE_DIR &&
        node->type != OA_VFS_TYPE_SYMLINK) {
        return 0;
    }
    if (node->link_target < -1 || node->link_target >= OA_VFS_PERSIST_NODES) {
        return 0;
    }
    if (node->parent < -1 || node->parent >= OA_VFS_PERSIST_NODES) {
        return 0;
    }
    if (node->first_child < -1 || node->first_child >= OA_VFS_PERSIST_NODES) {
        return 0;
    }
    if (node->next_sibling < -1 || node->next_sibling >= OA_VFS_PERSIST_NODES) {
        return 0;
    }
    if (node->size > OA_VFS_FILE_MAX || node->name[OA_VFS_NAME_MAX] != 0) {
        return 0;
    }
    return 1;
}

static int snapshot_valid(void) {
    if (g_snapshot.magic != OA_VFS_SNAPSHOT_MAGIC ||
        g_snapshot.version != OA_VFS_SNAPSHOT_VERSION ||
        g_snapshot.nodes != OA_VFS_PERSIST_NODES) {
        return 0;
    }
    if (!g_snapshot.data[0].used ||
        g_snapshot.data[0].type != OA_VFS_TYPE_DIR ||
        g_snapshot.data[0].parent != -1) {
        return 0;
    }
    for (int i = 0; i < OA_VFS_PERSIST_NODES; i++) {
        if (!snapshot_node_valid(&g_snapshot.data[i])) {
            return 0;
        }
    }
    return 1;
}

static void snapshot_build(void) {
    memset(&g_snapshot, 0, sizeof(g_snapshot));
    g_snapshot.magic = OA_VFS_SNAPSHOT_MAGIC;
    g_snapshot.version = OA_VFS_SNAPSHOT_VERSION;
    g_snapshot.nodes = OA_VFS_PERSIST_NODES;
    g_snapshot.reserved = 0;
    for (int i = 0; i < OA_VFS_PERSIST_NODES; i++) {
        vfs_ramfs_node_t *entry = g_nodes[i];
        oa_vfs_snapshot_node_t *dst = &g_snapshot.data[i];
        if (!entry || !entry->used) {
            continue;
        }
        dst->used = entry->used;
        dst->type = entry->type;
        dst->parent = entry->parent;
        dst->first_child =
            entry->first_child >= -1 &&
                    entry->first_child < OA_VFS_PERSIST_NODES
                ? entry->first_child
                : -1;
        dst->next_sibling =
            entry->next_sibling >= -1 &&
                    entry->next_sibling < OA_VFS_PERSIST_NODES
                ? entry->next_sibling
                : -1;
        dst->size = entry->size;
        dst->mode = entry->mode;
        dst->uid = entry->uid;
        dst->gid = entry->gid;
        dst->link_target = entry->link_target;
        memcpy(dst->name, entry->name, sizeof(dst->name));
        g_snapshot.times[i].atime = entry->atime;
        g_snapshot.times[i].mtime = entry->mtime;
        g_snapshot.times[i].ctime = entry->ctime;
        if (entry->data && entry->size > 0) {
            unsigned long copy = entry->size < OA_VFS_FILE_MAX
                                     ? entry->size
                                     : OA_VFS_FILE_MAX;
            memcpy(dst->data, entry->data, copy);
        }
    }
}

static void snapshot_restore(void) {
    for (int i = 0; i < OA_VFS_PERSIST_NODES; i++) {
        vfs_ramfs_node_t *entry = g_nodes[i];
        oa_vfs_snapshot_node_t *src = &g_snapshot.data[i];
        if (!entry) {
            continue;
        }
        ramfs_release_data(entry);
        memset(entry, 0, sizeof(*entry));
        entry->used = src->used;
        entry->type = src->type;
        entry->parent = src->parent;
        entry->first_child = src->first_child;
        entry->next_sibling = src->next_sibling;
        entry->size = 0;
        entry->mode = src->mode;
        entry->uid = src->uid;
        entry->gid = src->gid;
        entry->link_target = src->link_target;
        entry->atime = g_snapshot.times[i].atime;
        entry->mtime = g_snapshot.times[i].mtime;
        entry->ctime = g_snapshot.times[i].ctime;
        if (entry->used && entry->atime == 0 && entry->mtime == 0 &&
            entry->ctime == 0) {
            entry->atime = vfs_now_sec();
            entry->mtime = entry->atime;
            entry->ctime = entry->atime;
        }
        entry->volatile_node = 0;
        memcpy(entry->name, src->name, sizeof(entry->name));
        if (src->used && src->size > 0 && src->size <= OA_VFS_FILE_MAX &&
            ramfs_reserve(entry, src->size) == 0) {
            memcpy(entry->data, src->data, src->size);
            entry->size = src->size;
        }
        ramfs_node_handle(i, &entry->node);
    }
}

static int vfs_persist(void) {
    if (!g_persist) {
        return 0;
    }
    snapshot_build();
    if (!vfs_backend_store_save) {
        return 0;
    }
    return vfs_backend_store_save(&g_snapshot, sizeof(g_snapshot));
}

static int make_file_at(int parent, const char *name, const char *data,
                        unsigned long size) {
    int node = ramfs_create_node(parent, name, OA_VFS_TYPE_FILE, 0);
    if (node < 0) {
        return node;
    }
    if (size > OA_VFS_FILE_MAX) {
        size = OA_VFS_FILE_MAX;
    }
    if (size > 0) {
        int rc = ramfs_reserve(g_nodes[node], size);
        if (rc < 0) {
            return rc;
        }
        memcpy(g_nodes[node]->data, data, size);
    }
    g_nodes[node]->size = size;
    return node;
}

static int make_file(const char *name, const char *data, unsigned long size) {
    int node = ramfs_create_node(0, name, OA_VFS_TYPE_FILE, 0);
    if (node < 0) {
        return node;
    }
    if (size > OA_VFS_FILE_MAX) {
        size = OA_VFS_FILE_MAX;
    }
    if (size > 0) {
        int rc = ramfs_reserve(g_nodes[node], size);
        if (rc < 0) {
            return rc;
        }
        memcpy(g_nodes[node]->data, data, size);
    }
    g_nodes[node]->size = size;
    return node;
}

static int node_lookup(vfs_node_t *dir, const char *name, vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out) {
        return -22;
    }
    if (dir->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (!dir->ops || !dir->ops->lookup) {
        return -30;
    }
    return dir->ops->lookup(dir, name, out);
}

static int node_create(vfs_node_t *dir, const char *name, int type,
                       vfs_node_t *out) {
    if (!dir || !name || !name[0] || !out ||
        (type != OA_VFS_TYPE_FILE && type != OA_VFS_TYPE_DIR &&
         type != OA_VFS_TYPE_SYMLINK)) {
        return -22;
    }
    if (dir->type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (!dir->ops || !dir->ops->create) {
        return -30;
    }
    return dir->ops->create(dir, name, type, out);
}

static int node_unlink(vfs_node_t *dir, const char *name) {
    if (!dir || !name || !name[0]) {
        return -22;
    }
    if (!dir->ops || !dir->ops->unlink) {
        return -30;
    }
    return dir->ops->unlink(dir, name);
}

static int node_rmdir(vfs_node_t *dir, const char *name) {
    if (!dir || !name || !name[0]) {
        return -22;
    }
    if (!dir->ops || !dir->ops->rmdir) {
        return -30;
    }
    return dir->ops->rmdir(dir, name);
}

static long node_read(vfs_node_t *node, unsigned long offset, void *buf,
                      unsigned long len) {
    if (!node || !node->ops || !node->ops->read) {
        return -30;
    }
    return node->ops->read(node, offset, buf, len);
}

static long node_write(vfs_node_t *node, unsigned long offset, const void *buf,
                       unsigned long len) {
    if (!node || !node->ops || !node->ops->write) {
        return -30;
    }
    return node->ops->write(node, offset, buf, len);
}

static int node_truncate(vfs_node_t *node, unsigned long size) {
    if (!node || !node->ops || !node->ops->truncate) {
        return -30;
    }
    return node->ops->truncate(node, size);
}

static int node_stat(vfs_node_t *node, oa_vfs_stat_t *out) {
    if (!node || !out || !node->ops || !node->ops->stat) {
        return -22;
    }
    return node->ops->stat(node, out);
}

static long node_readdir(vfs_node_t *node, unsigned long index,
                         oa_vfs_dirent_t *out) {
    if (!node || !out || !node->ops || !node->ops->readdir) {
        return -22;
    }
    return node->ops->readdir(node, index, out);
}

static int node_sync(vfs_node_t *node) {
    if (!node || !node->ops || !node->ops->sync) {
        return 0;
    }
    return node->ops->sync(node);
}

int vfs_fd_flags(int pid, int fd, int *out_flags) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd || !out_flags) {
        return -9;
    }
    *out_flags = VFS_FDS(pid)[fd].ofd->flags;
    return 0;
}

static int vfs_node_perm(const vfs_node_t *node, unsigned int want) {
    if (!node) {
        return -22;
    }
    if (g_caller_uid == 0 || (want & OA_VFS_PERM_RWX) == 0) {
        return 0;
    }
    oa_vfs_stat_t st;
    int rc = node_stat((vfs_node_t *)node, &st);
    if (rc < 0) {
        return rc;
    }
    return vfs_perm(g_caller_uid, &st, want);
}

static int vfs_node_owner_or_root(const vfs_node_t *node) {
    if (g_caller_uid == 0) {
        return 1;
    }
    oa_vfs_stat_t st;
    if (!node || node_stat((vfs_node_t *)node, &st) < 0) {
        return 0;
    }
    return st.uid == g_caller_uid;
}

static int vfs_can_remove(const vfs_node_t *parent,
                          const vfs_node_t *node) {
    if (g_caller_uid == 0) {
        return 1;
    }
    oa_vfs_stat_t pst;
    oa_vfs_stat_t nst;
    if (!parent || !node ||
        node_stat((vfs_node_t *)parent, &pst) < 0 ||
        node_stat((vfs_node_t *)node, &nst) < 0) {
        return 0;
    }
    return nst.uid == g_caller_uid || pst.uid == g_caller_uid;
}

static int vfs_writebuf_acquire(void) {
    for (int i = 0; i < OA_VFS_WRITEBUFS; i++) {
        if (!g_writebuf_used[i]) {
            g_writebuf_used[i] = 1;
            g_writebuf_active++;
            return i + 1;
        }
    }
    return 0;
}

static void vfs_writebuf_release(oa_vfs_ofd_t *file) {
    if (!file) {
        return;
    }
    int slot = file->wbuf_slot;
    if (slot > 0 && slot <= OA_VFS_WRITEBUFS &&
        g_writebuf_used[slot - 1]) {
        g_writebuf_used[slot - 1] = 0;
        if (g_writebuf_active > 0) {
            g_writebuf_active--;
        }
    }
    file->wbuf_slot = 0;
    file->wbuf_off = 0;
    file->wbuf_len = 0;
}

static int vfs_fd_flush(oa_vfs_ofd_t *file) {
    if (!file || file->wbuf_slot <= 0 || file->wbuf_len == 0) {
        return 0;
    }
    int slot = file->wbuf_slot - 1;
    long n = node_write(&file->node, file->wbuf_off, g_writebuf[slot],
                        file->wbuf_len);
    if (n != (long)file->wbuf_len) {
        return n < 0 ? (int)n : -5;
    }
    file->wbuf_len = 0;
    vfs_cache_invalidate(file->node.fs, file->node.id);
    return 0;
}

static oa_vfs_ofd_t *vfs_ofd_open(const vfs_node_t *node, int flags,
                                  long offset) {
    if (!node) {
        return 0;
    }
    oa_vfs_ofd_t *ofd = (oa_vfs_ofd_t *)vfs_alloc(sizeof(*ofd), 8);
    if (!ofd) {
        return 0;
    }
    memset(ofd, 0, sizeof(*ofd));
    ofd->refs = 1;
    ofd->node = *node;
    ofd->flags = flags;
    ofd->offset = offset;
    return ofd;
}

static void vfs_ofd_retain(oa_vfs_ofd_t *ofd) {
    if (ofd) {
        ofd->refs++;
    }
}

static int vfs_ofd_close(oa_vfs_ofd_t *ofd) {
    if (!ofd) {
        return 0;
    }
    int frc = vfs_fd_flush(ofd);
    if (frc >= 0) {
        frc = node_sync(&ofd->node);
    }
    if (ofd->refs > 1) {
        ofd->refs--;
        return frc < 0 ? frc : 0;
    }
    vfs_node_t node = ofd->node;
    vfs_writebuf_release(ofd);
    vfs_free(ofd);
    if (node.ops && node.ops->closed) {
        (void)node.ops->closed(&node);
    }
    return frc < 0 ? frc : 0;
}

static int vfs_flush_node(int fs, int id) {
    if (g_writebuf_active <= 0) {
        return 0;
    }
    int result = 0;
    for (int b = 0; b < OA_VFS_PID_BUCKETS; b++) {
        for (oa_vfs_proc_t *p = g_procs[b]; p; p = p->next) {
            for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
                oa_vfs_ofd_t *file = p->fds[fd].ofd;
                if (!p->fds[fd].used || !file || file->wbuf_len == 0 ||
                    file->node.fs != fs || file->node.id != id) {
                    continue;
                }
                int rc = vfs_fd_flush(file);
                if (rc < 0 && result == 0) {
                    result = rc;
                }
            }
        }
    }
    return result;
}

static void vfs_root_handle(vfs_node_t *out) {
    memset(out, 0, sizeof(*out));
    if (g_nodes[0]) {
        *out = g_nodes[0]->node;
    }
}

static int resolve_parent_node(const char *path, vfs_node_t *parent,
                               char *leaf) {
    if (!path || path[0] != '/' || !parent || !leaf) {
        return -22;
    }
    vfs_node_t cur;
    vfs_root_handle(&cur);
    if (vfs_node_perm(&cur, OA_VFS_PERM_EXEC) < 0) {
        return -13;
    }
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            *parent = cur;
            leaf[0] = 0;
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
        if (!*q) {
            *parent = cur;
            return copy_name(leaf, comp);
        }

        vfs_node_t next;
        int rc = node_lookup(&cur, comp, &next);
        if (rc < 0) {
            return rc;
        }
        if (vfs_node_perm(&next, OA_VFS_PERM_EXEC) < 0) {
            return -13;
        }
        cur = next;
    }
}

static int resolve_path_node(const char *path, vfs_node_t *out) {
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(path, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        *out = parent;
        return 0;
    }
    return node_lookup(&parent, leaf, out);
}

static int resolve_path_follow(const char *path, vfs_node_t *out) {
    if (!path || path[0] != '/' || !out) {
        return -22;
    }
    char current[OA_VFS_PATH_MAX];
    unsigned long n = text_len(path);
    if (n + 1 > sizeof(current)) {
        return -36;
    }
    memcpy(current, path, n + 1);
    for (int depth = 0; depth < 8; depth++) {
        vfs_node_t node;
        int rc = resolve_path_node(current, &node);
        if (rc < 0) {
            return rc;
        }
        if (node.type != OA_VFS_TYPE_SYMLINK) {
            *out = node;
            return 0;
        }
        if (node.ops != &g_ramfs_ops) {
            return -95;
        }
        vfs_ramfs_node_t *entry = ramfs_get(node.id);
        if (!entry || !entry->used || entry->type != OA_VFS_TYPE_SYMLINK) {
            return -22;
        }
        unsigned long tlen = entry->size;
        if (tlen >= OA_VFS_FILE_MAX) {
            tlen = OA_VFS_FILE_MAX - 1;
        }
        char target[OA_VFS_PATH_MAX];
        if (tlen + 1 > sizeof(target)) {
            return -36;
        }
        if (tlen > 0 && !entry->data) {
            return -5;
        }
        if (tlen > 0) {
            memcpy(target, entry->data, tlen);
        }
        target[tlen] = 0;
        if (!target[0]) {
            return -2;
        }
        char combined[OA_VFS_PATH_MAX];
        if (target[0] == '/') {
            unsigned long cn = text_len(target);
            if (cn + 1 > sizeof(combined)) {
                return -36;
            }
            memcpy(combined, target, cn + 1);
        } else {
            unsigned long slash = n;
            while (slash > 0 && current[slash - 1] != '/') {
                slash--;
            }
            if (slash == 0) {
                slash = 1;
            }
            unsigned long base = slash == 1 ? 1 : slash - 1;
            unsigned long need = base + 1 + tlen + 1;
            if (need > sizeof(combined)) {
                return -36;
            }
            memcpy(combined, current, base);
            combined[base] = '/';
            memcpy(combined + base + 1, target, tlen + 1);
        }
        if (normalize_path(combined, current, sizeof(current)) < 0) {
            return -36;
        }
        n = text_len(current);
    }
    return -40;
}

static int ensure_dir_path(const char *path, vfs_node_t *out, int *created) {
    if (!path || path[0] != '/' || !out) {
        return -22;
    }
    vfs_node_t cur;
    vfs_root_handle(&cur);
    const char *p = path;
    for (;;) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            *out = cur;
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

        vfs_node_t next;
        int rc = node_lookup(&cur, comp, &next);
        if (rc == -2) {
            rc = node_create(&cur, comp, OA_VFS_TYPE_DIR, &next);
            if (rc < 0) {
                return rc;
            }
            if (created) {
                *created = 1;
            }
        } else if (rc < 0) {
            return rc;
        }
        cur = next;
    }
}

int vfs_resolve_node(const char *path, vfs_node_t *out) {
    if (!path || path[0] != '/' || !out) {
        return -22;
    }
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(path, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        *out = parent;
        return 0;
    }
    return node_lookup(&parent, leaf, out);
}

long vfs_node_read(vfs_node_t *node, unsigned long offset, void *buf,
                   unsigned long len) {
    if (!node || !buf) {
        return -22;
    }
    return node_read(node, offset, buf, len);
}

int vfs_write_file(const char *path, const void *data, unsigned long len) {
    if (!path || path[0] != '/' || (!data && len)) {
        return -22;
    }
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(path, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0] || parent.type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    vfs_node_t node;
    rc = node_lookup(&parent, leaf, &node);
    if (rc == -2) {
        rc = node_create(&parent, leaf, OA_VFS_TYPE_FILE, &node);
        if (rc < 0) {
            return rc;
        }
    } else if (rc < 0) {
        return rc;
    }
    if (node.type != OA_VFS_TYPE_FILE) {
        return -21;
    }
    long written = node_write(&node, 0, data, len);
    if (written < 0) {
        return -5;
    }
    if ((unsigned long)written != len ||
        node_truncate(&node, (unsigned long)written) < 0) {
        return -5;
    }
    return 0;
}

int vfs_mount_node(const char *path, const vfs_node_t *root) {
    if (!path || path[0] != '/' || !root || root->type != OA_VFS_TYPE_DIR) {
        return -22;
    }
    vfs_node_t node;
    int created = 0;
    int rc = ensure_dir_path(path, &node, &created);
    if (rc < 0) {
        return rc;
    }
    if (node.type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (node.ops != &g_ramfs_ops) {
        return -16;
    }
    rc = ramfs_bind_mount(node.id, root);
    if (rc < 0) {
        return rc;
    }
    return created ? 1 : 0;
}

int vfs_mount_ready(void) {
    return vfs_backend_mount_ready ? vfs_backend_mount_ready() : 1;
}

int vfs_mount_retry(void) {
    if (vfs_mount_ready()) {
        return 0;
    }
    int changed = vfs_backend_mount_all ? vfs_backend_mount_all() : 0;
    if (changed > 0 && g_persist) {
        vfs_persist();
    }
    return changed > 0 ? 1 : 0;
}

int vfs_init(void) {
    g_rt = runtime_default();
    g_mem_ops = 0;
    g_mem_ctx = 0;
    if (g_rt && g_rt->ops && g_rt->ops->get_iface) {
        oa_iface_t iface;
        if (g_rt->ops->get_iface(g_rt, OA_IFACE_MEM, 0, &iface) == OA_OK) {
            g_mem_ops = (const oa_mem_ops_t *)iface.ops;
            g_mem_ctx = iface.ctx;
        }
    }

    memset(g_procs, 0, sizeof(g_procs));
    memset(g_cache, 0, sizeof(g_cache));
    g_cache_age = 0;
    memset(&g_snapshot, 0, sizeof(g_snapshot));
    g_persist = 0;
    g_caller_uid = 0;

    int rc = ramfs_prepare();
    if (rc < 0) {
        return rc;
    }

    g_nodes[0]->used = 1;
    g_nodes[0]->type = OA_VFS_TYPE_DIR;
    g_nodes[0]->parent = -1;
    g_nodes[0]->first_child = -1;
    g_nodes[0]->next_sibling = -1;
    g_nodes[0]->mode = OA_VFS_MODE_DIR;
    g_nodes[0]->uid = 0;
    g_nodes[0]->gid = 0;
    g_nodes[0]->name[0] = '/';
    g_nodes[0]->name[1] = 0;
    ramfs_node_handle(0, &g_nodes[0]->node);

    make_file("hello.txt", "hello from microkernel vfs\n",
              sizeof("hello from microkernel vfs\n") - 1);
    make_file("motd", "OS-Anything microkernel vfs 0.1\n",
              sizeof("OS-Anything microkernel vfs 0.1\n") - 1);
    int etc = ramfs_create_node(0, "etc", OA_VFS_TYPE_DIR, 0);
    if (etc >= 0) {
        make_file_at(etc, "version",
                     "OS-Anything microkernel vfs 0.1",
                     sizeof("OS-Anything microkernel vfs 0.1") - 1);
        make_file_at(etc, "passwd",
                     "root:x:0:0:root:/root:/bin/sh\n"
                     "nobody:x:65534:65534:nobody:/:/bin/false\n",
                     sizeof("root:x:0:0:root:/root:/bin/sh\n"
                            "nobody:x:65534:65534:nobody:/:/bin/false\n") - 1);
    }
    int sysdir = ramfs_find_child(0, "system");
    if (sysdir < 0) {
        sysdir = ramfs_create_node(0, "system", OA_VFS_TYPE_DIR, 0);
        if (sysdir >= 0) {
            g_nodes[sysdir]->mode = 0700U;
        }
    }
    int users = ramfs_find_child(0, "users");
    if (users < 0) {
        users = ramfs_create_node(0, "users", OA_VFS_TYPE_DIR, 0);
        if (users >= 0) {
            g_nodes[users]->mode = 0755U;
            int public_dir =
                ramfs_create_node(users, "Public", OA_VFS_TYPE_DIR, 0);
            if (public_dir >= 0) {
                g_nodes[public_dir]->mode = 0777U;
            }
        }
    }
    if (vfs_backend_store_init && vfs_backend_store_init() == 0) {
        long loaded = vfs_backend_store_load
                           ? vfs_backend_store_load(&g_snapshot, sizeof(g_snapshot))
                           : 0;
        int restored = loaded > 0 && snapshot_valid();
        if (restored) {
            snapshot_restore();
        }
        g_persist = 1;
        if (!restored) {
            vfs_persist();
        }
    }

    /* In-memory scratch space: frequent queue/telemetry/cache files must not
     * hit the persistent disk filesystem or survive reboot.  Its directory
     * metadata may be snapshotted, but children live in volatile node slots
     * and are never restored. */
    int tmp = ramfs_find_child(0, "tmp");
    if (tmp < 0) {
        tmp = ramfs_create_node(0, "tmp", OA_VFS_TYPE_DIR, 0);
    }
    if (tmp >= 0) {
        g_nodes[tmp]->volatile_node = 1;
        g_nodes[tmp]->mode = 0777U;
        g_nodes[tmp]->first_child = -1;
    }

    int dev = ramfs_find_child(0, "dev");
    if (dev < 0) {
        dev = ramfs_create_node(0, "dev", OA_VFS_TYPE_DIR, 0);
    }
    if (dev >= 0) {
        g_nodes[dev]->mode = 0755U;
        int shm = ramfs_find_child(dev, "shm");
        if (shm < 0) {
            shm = ramfs_create_node(dev, "shm", OA_VFS_TYPE_DIR, 0);
        }
        if (shm >= 0) {
            g_nodes[shm]->volatile_node = 1;
            g_nodes[shm]->mode = 0777U;
            g_nodes[shm]->first_child = -1;
        }
    }

    int changed = vfs_backend_mount_all ? vfs_backend_mount_all() : 0;
    if (changed > 0 && g_persist) {
        vfs_persist();
    }
    return 0;
}

static int vfs_open_common(int pid, const char *path, int flags,
                           unsigned int mode) {
    if (!valid_pid(pid)) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }

    int access = flags & OA_VFS_O_ACCMODE;
    if (access > OA_VFS_O_RDWR) {
        return -22;
    }

    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }

    vfs_node_t node;
    if (!leaf[0]) {
        if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
            (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
            return -17;
        }
        node = parent;
    } else {
        rc = node_lookup(&parent, leaf, &node);
        if (rc == -2) {
            if (!(flags & OA_VFS_O_CREAT)) {
                return -2;
            }
            if (vfs_node_perm(&parent, OA_VFS_PERM_WRITE) < 0) {
                return -13;
            }
            rc = node_create(&parent, leaf, OA_VFS_TYPE_FILE, &node);
            if (rc < 0) {
                return rc;
            }
            if (mode != 0 && node.fs == OA_VFS_FS_RAMFS) {
                vfs_ramfs_node_t *created = ramfs_get(node.id);
                if (created) {
                    created->mode = mode & 07777U;
                }
            }
        } else if (rc < 0) {
            return rc;
        } else if ((flags & (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) ==
                   (OA_VFS_O_CREAT | OA_VFS_O_EXCL)) {
            return -17;
        } else if (node.type == OA_VFS_TYPE_SYMLINK) {
            rc = resolve_path_follow(abspath, &node);
            if (rc < 0) {
                return rc;
            }
        }
    }

    unsigned int want = 0;
    if (access == OA_VFS_O_RDONLY) {
        want |= OA_VFS_PERM_READ;
    } else if (access == OA_VFS_O_WRONLY) {
        want |= OA_VFS_PERM_WRITE;
    } else if (access == OA_VFS_O_RDWR) {
        want |= OA_VFS_PERM_READ | OA_VFS_PERM_WRITE;
    }
    if (flags & (OA_VFS_O_CREAT | OA_VFS_O_TRUNC | OA_VFS_O_APPEND)) {
        want |= OA_VFS_PERM_WRITE;
    }
    if (vfs_node_perm(&node, want) < 0) {
        return -13;
    }

    if (node.type == OA_VFS_TYPE_DIR) {
        if (access != OA_VFS_O_RDONLY) {
            return -21;
        }
    } else {
        int frc = vfs_flush_node(node.fs, node.id);
        if (frc < 0) {
            return frc;
        }
        if ((flags & OA_VFS_O_TRUNC) && access != OA_VFS_O_RDONLY) {
            rc = node_truncate(&node, 0);
            if (rc < 0) {
                return rc;
            }
        }
    }

    oa_vfs_stat_t st;
    if (node_stat(&node, &st) < 0) {
        return -5;
    }
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        if (!VFS_FDS(pid)[fd].used) {
            long offset = (flags & OA_VFS_O_APPEND) ? (long)st.size : 0;
            oa_vfs_ofd_t *ofd = vfs_ofd_open(&node, flags, offset);
            if (!ofd) {
                return -28;
            }
            VFS_FDS(pid)[fd].used = 1;
            VFS_FDS(pid)[fd].ofd = ofd;
            return fd;
        }
    }
    return -24;
}

int vfs_open(int pid, const char *path, int flags) {
    return vfs_open_common(pid, path, flags, 0);
}

int vfs_open_mode(int pid, const char *path, int flags, unsigned int mode) {
    return vfs_open_common(pid, path, flags, mode);
}

long vfs_read(int pid, int fd, void *buf, unsigned long len) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    if (file->node.type == OA_VFS_TYPE_DIR) {
        return -21;
    }
    if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_WRONLY) {
        return -9;
    }
    if (len == 0) {
        return 0;
    }
    if (!buf && len) {
        return -22;
    }
    if (file->offset < 0) {
        return -22;
    }
    int frc = vfs_flush_node(file->node.fs, file->node.id);
    if (frc < 0) {
        return frc;
    }
    long n = node_read(&file->node, (unsigned long)file->offset, buf, len);
    if (n > 0) {
        file->offset += n;
    }
    return n;
}

static long vfs_write_impl(int pid, int fd, const void *buf,
                           unsigned long len) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    if (file->node.type == OA_VFS_TYPE_DIR) {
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
    if (file->offset < 0) {
        return -22;
    }
    oa_vfs_stat_t st;
    if (node_stat(&file->node, &st) < 0) {
        return -5;
    }
    unsigned long size = st.size;
    if (file->wbuf_slot > 0 && file->wbuf_len > 0 &&
        file->wbuf_off + file->wbuf_len > size) {
        size = file->wbuf_off + file->wbuf_len;
    }
    unsigned long offset = (file->flags & OA_VFS_O_APPEND)
                               ? size
                               : (unsigned long)file->offset;
    if (file->wbuf_slot <= 0) {
        file->wbuf_slot = vfs_writebuf_acquire();
    }
    if (file->wbuf_slot <= 0) {
        long n = node_write(&file->node, offset, buf, len);
        if (n > 0) {
            file->offset = (long)(offset + (unsigned long)n);
        }
        return n;
    }
    unsigned char *wb = g_writebuf[file->wbuf_slot - 1];
    const unsigned char *src = (const unsigned char *)buf;
    unsigned long remaining = len;
    unsigned long total = 0;
    while (remaining > 0) {
        if (file->wbuf_len > 0 &&
            (offset < file->wbuf_off ||
             offset > file->wbuf_off + file->wbuf_len)) {
            int rc = vfs_fd_flush(file);
            if (rc < 0) {
                return rc;
            }
        }
        if (file->wbuf_len == 0) {
            file->wbuf_off = offset;
        }
        if (offset < file->wbuf_off) {
            int rc = vfs_fd_flush(file);
            if (rc < 0) {
                return rc;
            }
            file->wbuf_off = offset;
        }
        unsigned long rel = offset - file->wbuf_off;
        if (rel >= OA_VFS_WRITEBUF_SIZE || rel > file->wbuf_len) {
            int rc = vfs_fd_flush(file);
            if (rc < 0) {
                return rc;
            }
            file->wbuf_off = offset;
            rel = 0;
        }
        unsigned long space = OA_VFS_WRITEBUF_SIZE - rel;
        unsigned long take = remaining < space ? remaining : space;
        memcpy(wb + rel, src, take);
        if (rel + take > file->wbuf_len) {
            file->wbuf_len = rel + take;
        }
        offset += take;
        src += take;
        remaining -= take;
        total += take;
        if (file->wbuf_len >= OA_VFS_WRITEBUF_SIZE) {
            int rc = vfs_fd_flush(file);
            if (rc < 0) {
                return rc;
            }
        }
    }
    file->offset = (long)offset;
    return (long)total;
}

long vfs_write(int pid, int fd, const void *buf, unsigned long len) {
    long n = vfs_write_impl(pid, fd, buf, len);
    if (n > 0 && valid_pid(pid) && fd >= OA_VFS_FD_FIRST &&
        fd < OA_VFS_MAX_FDS && VFS_FDS(pid)[fd].used &&
        VFS_FDS(pid)[fd].ofd) {
        oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
        vfs_cache_invalidate(file->node.fs, file->node.id);
    }
    return n;
}

void vfs_cache_invalidate(int fs, int node) {
    int canonical = vfs_cache_node_id(fs, node);
    for (int i = 0; i < OA_VFS_CACHE_PAGES; i++) {
        if (g_cache[i].used && g_cache[i].fs == fs &&
            g_cache[i].node == canonical) {
            if (g_mem_ops && g_mem_ops->release) {
                g_mem_ops->release(g_mem_ctx, (void *)g_cache[i].pa);
            }
            g_cache[i].used = 0;
        }
    }
}

unsigned long vfs_cache_get(int pid, int fd, unsigned long offset) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return 0;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    if (vfs_flush_node(file->node.fs, file->node.id) < 0) {
        return 0;
    }
    unsigned long page_index = offset / 4096UL;
    int cache_node = vfs_cache_node_id(file->node.fs, file->node.id);
    for (int i = 0; i < OA_VFS_CACHE_PAGES; i++) {
        if (g_cache[i].used && g_cache[i].fs == file->node.fs &&
            g_cache[i].node == cache_node &&
            g_cache[i].page == page_index) {
            g_cache[i].age = ++g_cache_age;
            if (g_mem_ops && g_mem_ops->retain) {
                g_mem_ops->retain(g_mem_ctx, (void *)g_cache[i].pa);
            }
            return g_cache[i].pa;
        }
    }

    void *page = vfs_alloc(4096, 4096);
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
        vfs_free(page);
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
        if (g_mem_ops && g_mem_ops->release) {
            g_mem_ops->release(g_mem_ctx, (void *)g_cache[slot].pa);
        }
    }
    g_cache[slot].used = 1;
    g_cache[slot].fs = file->node.fs;
    g_cache[slot].node = cache_node;
    g_cache[slot].page = page_index;
    g_cache[slot].pa = (unsigned long)page;
    g_cache[slot].age = ++g_cache_age;
    if (g_mem_ops && g_mem_ops->retain) {
        g_mem_ops->retain(g_mem_ctx, page);
    }
    return (unsigned long)page;
}

long vfs_seek(int pid, int fd, long offset, int whence) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    int frc = vfs_flush_node(file->node.fs, file->node.id);
    if (frc < 0) {
        return frc;
    }
    oa_vfs_stat_t st;
    if (node_stat(&file->node, &st) < 0) {
        return -5;
    }
    if (file->node.type == OA_VFS_TYPE_DIR) {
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

int vfs_close(int pid, int fd) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used) {
        return -9;
    }
    int frc = vfs_ofd_close(VFS_FDS(pid)[fd].ofd);
    VFS_FDS(pid)[fd].used = 0;
    VFS_FDS(pid)[fd].ofd = 0;
    return frc < 0 ? frc : 0;
}

int vfs_dup(int src_pid, int dst_pid, int fd) {
    if (!valid_pid(src_pid) || !valid_pid(dst_pid) ||
        fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(src_pid)[fd].used || !VFS_FDS(src_pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *ofd = VFS_FDS(src_pid)[fd].ofd;
    int frc = vfs_fd_flush(ofd);
    if (frc < 0) {
        return frc;
    }
    for (int dst = OA_VFS_FD_FIRST; dst < OA_VFS_MAX_FDS; dst++) {
        if (!VFS_FDS(dst_pid)[dst].used) {
            VFS_FDS(dst_pid)[dst].used = 1;
            VFS_FDS(dst_pid)[dst].ofd = ofd;
            vfs_ofd_retain(ofd);
            return dst;
        }
    }
    return -24;
}

int vfs_dup2(int pid, int src, int dst) {
    if (!valid_pid(pid) || src < OA_VFS_FD_FIRST || src >= OA_VFS_MAX_FDS ||
        dst < OA_VFS_FD_FIRST || dst >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[src].used || !VFS_FDS(pid)[src].ofd) {
        return -9;
    }
    if (src == dst) {
        return dst;
    }
    if (VFS_FDS(pid)[dst].used) {
        (void)vfs_close(pid, dst);
    }
    oa_vfs_ofd_t *ofd = VFS_FDS(pid)[src].ofd;
    int frc = vfs_fd_flush(ofd);
    if (frc < 0) {
        return frc;
    }
    VFS_FDS(pid)[dst].used = 1;
    VFS_FDS(pid)[dst].ofd = ofd;
    vfs_ofd_retain(ofd);
    return dst;
}

int vfs_fd_valid(int pid, int fd) {
    return valid_pid(pid) && fd >= OA_VFS_FD_FIRST && fd < OA_VFS_MAX_FDS &&
           VFS_FDS(pid)[fd].used && VFS_FDS(pid)[fd].ofd;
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

int vfs_clone_process(int src_pid, int dst_pid) {
    if (src_pid <= 0 || dst_pid <= 0 || src_pid == dst_pid) {
        return -22;
    }
    if (vfs_process_cleanup(dst_pid) != 0) {
        return -22;
    }
    oa_vfs_proc_t *src = vfs_proc(src_pid, 0);
    if (!src) {
        return 0;
    }
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        oa_vfs_fd_t *in = &src->fds[fd];
        if (!in->used || !in->ofd) {
            continue;
        }
        int frc = vfs_fd_flush(in->ofd);
        if (frc < 0) {
            return frc;
        }
        oa_vfs_fd_t *out = &VFS_FDS(dst_pid)[fd];
        out->used = 1;
        out->ofd = in->ofd;
        vfs_ofd_retain(in->ofd);
    }
    for (int i = 0; i < OA_VFS_PATH_MAX; i++) {
        VFS_CWD(dst_pid)[i] = src->cwd[i];
    }
    return 0;
}

int vfs_process_cleanup(int pid) {
    if (!valid_pid(pid)) {
        return -22;
    }
    oa_vfs_proc_t *p = vfs_proc(pid, 0);
    if (!p) {
        return -22;
    }
    for (int fd = OA_VFS_FD_FIRST; fd < OA_VFS_MAX_FDS; fd++) {
        if (p->fds[fd].used) {
            (void)vfs_ofd_close(p->fds[fd].ofd);
        }
        p->fds[fd].used = 0;
        p->fds[fd].ofd = 0;
    }
    p->cwd[0] = '/';
    p->cwd[1] = 0;
    return 0;
}

long vfs_readdir(int pid, int fd, oa_vfs_dirent_t *out) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    if (!out) {
        return -22;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    if (file->offset < 0) {
        return -22;
    }
    long rc =
        node_readdir(&file->node, (unsigned long)file->offset, out);
    if (rc <= 0) {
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
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -17;
    }
    if (vfs_node_perm(&parent, OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) <
        0) {
        return -13;
    }
    vfs_node_t existing;
    rc = node_lookup(&parent, leaf, &existing);
    if (rc == 0) {
        if (parent.ops == &g_ramfs_ops && existing.ops != &g_ramfs_ops) {
            return -22;
        }
        /* Persistent boot media may already contain the directory; make the
         * boot-script mkdir idempotent instead of failing the whole run. */
        if (existing.type == OA_VFS_TYPE_DIR) {
            return 0;
        }
        return -17;
    }
    if (rc != -2) {
        return rc;
    }
    return node_create(&parent, leaf, OA_VFS_TYPE_DIR, &existing);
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
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -21;
    }
    if (vfs_node_perm(&parent, OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) <
        0) {
        return -13;
    }
    vfs_node_t node;
    rc = node_lookup(&parent, leaf, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.ops == &g_ramfs_ops && node.type != OA_VFS_TYPE_FILE &&
        node.type != OA_VFS_TYPE_SYMLINK) {
        return -21;
    }
    if (!vfs_can_remove(&parent, &node)) {
        return -13;
    }
    return node_unlink(&parent, leaf);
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
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -22;
    }
    if (vfs_node_perm(&parent, OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) <
        0) {
        return -13;
    }
    vfs_node_t node;
    rc = node_lookup(&parent, leaf, &node);
    if (rc < 0) {
        return rc;
    }
    if (!vfs_can_remove(&parent, &node)) {
        return -13;
    }
    if (node.ops == &g_ramfs_ops) {
        if (node.type != OA_VFS_TYPE_DIR) {
            return -20;
        }
        vfs_ramfs_node_t *entry = ramfs_get(node.id);
        if (!entry || entry->first_child >= 0) {
            return -39;
        }
        if (path_is_cwd_prefix(abspath)) {
            return -16;
        }
    }
    return node_rmdir(&parent, leaf);
}

int vfs_stat(int pid, const char *path, oa_vfs_stat_t *out) {
    if (!valid_pid(pid) || !out) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    vfs_node_t node;
    int rc = resolve_path_follow(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    int frc = vfs_flush_node(node.fs, node.id);
    if (frc < 0) {
        return frc;
    }
    memset(out, 0, sizeof(*out));
    int src = node_stat(&node, out);
    if (src == 0 && out->ino == 0) {
        out->ino = 1;
    }
    return src;
}

int vfs_fstat(int pid, int fd, oa_vfs_stat_t *out) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd || !out) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    int frc = vfs_flush_node(file->node.fs, file->node.id);
    if (frc < 0) {
        return frc;
    }
    memset(out, 0, sizeof(*out));
    int src = node_stat(&file->node, out);
    if (src == 0 && out->ino == 0) {
        out->ino = 1;
    }
    return src;
}

int vfs_fsync(int pid, int fd) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    int frc = vfs_fd_flush(file);
    if (frc < 0) {
        return frc;
    }
    return node_sync(&file->node);
}

int vfs_ftruncate(int pid, int fd, unsigned long size) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    if (file->node.type == OA_VFS_TYPE_DIR) {
        return -21;
    }
    if ((file->flags & OA_VFS_O_ACCMODE) == OA_VFS_O_RDONLY) {
        return -22;
    }
    int frc = vfs_flush_node(file->node.fs, file->node.id);
    if (frc < 0) {
        return frc;
    }
    int rc = node_truncate(&file->node, size);
    if (rc < 0) {
        return rc;
    }
    vfs_cache_invalidate(file->node.fs, file->node.id);
    return 0;
}

int vfs_rename(int pid, const char *oldpath, const char *newpath) {
    if (!valid_pid(pid) || !oldpath || !newpath) {
        return -22;
    }
    char oldabs[OA_VFS_PATH_MAX];
    char newabs[OA_VFS_PATH_MAX];
    if (make_abs_path(pid, oldpath, oldabs, sizeof(oldabs)) < 0 ||
        make_abs_path(pid, newpath, newabs, sizeof(newabs)) < 0) {
        return -22;
    }
    vfs_node_t old_parent;
    vfs_node_t new_parent;
    char old_leaf[OA_VFS_NAME_MAX + 1];
    char new_leaf[OA_VFS_NAME_MAX + 1];
    int rc = resolve_parent_node(oldabs, &old_parent, old_leaf);
    if (rc < 0) {
        return rc;
    }
    if (!old_leaf[0]) {
        return -22;
    }
    vfs_node_t old_node;
    rc = node_lookup(&old_parent, old_leaf, &old_node);
    if (rc < 0) {
        return rc;
    }
    if (vfs_node_perm(&old_parent, OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) <
        0) {
        return -13;
    }
    if (!vfs_can_remove(&old_parent, &old_node)) {
        return -13;
    }
    rc = resolve_parent_node(newabs, &new_parent, new_leaf);
    if (rc < 0) {
        return rc;
    }
    if (!new_leaf[0]) {
        return -22;
    }
    if (vfs_node_perm(&new_parent, OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) <
        0) {
        return -13;
    }
    if (oa_streq(oldabs, newabs)) {
        return 0;
    }
    if (old_node.ops != &g_ramfs_ops) {
        if (!old_parent.ops || !old_parent.ops->rename ||
            old_parent.ops != new_parent.ops ||
            old_parent.ctx != new_parent.ctx) {
            return -95;
        }
        vfs_node_t existing;
        int have_existing = 0;
        rc = node_lookup(&new_parent, new_leaf, &existing);
        if (rc == 0) {
            if (existing.id == old_node.id) {
                return 0;
            }
            if (existing.type == OA_VFS_TYPE_DIR) {
                return -21;
            }
            if (!vfs_can_remove(&new_parent, &existing)) {
                return -13;
            }
            rc = vfs_flush_node(existing.fs, existing.id);
            if (rc < 0) {
                return rc;
            }
            have_existing = 1;
        } else if (rc != -2) {
            return rc;
        }
        rc = vfs_flush_node(old_node.fs, old_node.id);
        if (rc < 0) {
            return rc;
        }
        vfs_cache_invalidate(old_node.fs, old_node.id);
        if (have_existing) {
            vfs_cache_invalidate(existing.fs, existing.id);
        }
        rc = old_parent.ops->rename(&old_parent, old_leaf, &new_parent,
                                    new_leaf);
        if (rc >= 0) {
            vfs_cache_invalidate(old_node.fs, old_node.id);
            if (have_existing) {
                vfs_cache_invalidate(existing.fs, existing.id);
            }
        }
        return rc;
    }
    if (new_parent.ops != &g_ramfs_ops) {
        return -95;
    }
    {
        vfs_ramfs_node_t *old_entry = ramfs_get(old_node.id);
        vfs_ramfs_node_t *new_parent_entry = ramfs_get(new_parent.id);
        if (!old_entry || !new_parent_entry) {
            return -22;
        }
        if (old_entry->volatile_node != new_parent_entry->volatile_node) {
            return -18;
        }
    }
    if (old_node.type == OA_VFS_TYPE_DIR) {
        unsigned long old_len = text_len(oldabs);
        if (text_len(newabs) > old_len &&
            strncmp(newabs, oldabs, old_len) == 0 &&
            newabs[old_len] == '/') {
            return -22;
        }
    }
    vfs_node_t existing;
    rc = node_lookup(&new_parent, new_leaf, &existing);
    if (rc == 0) {
        if (existing.id == old_node.id) {
            return 0;
        }
        if (existing.ops != &g_ramfs_ops) {
            return -95;
        }
        if (existing.type == OA_VFS_TYPE_DIR) {
            vfs_ramfs_node_t *dir = ramfs_get(existing.id);
            if (!dir || dir->first_child >= 0) {
                return -39;
            }
        }
        if (!vfs_can_remove(&new_parent, &existing)) {
            return -13;
        }
        rc = vfs_flush_node(existing.fs, existing.id);
        if (rc < 0) {
            return rc;
        }
        ramfs_unlink_node(new_parent.id, existing.id);
    } else if (rc != -2) {
        return rc;
    }
    rc = vfs_flush_node(old_node.fs, old_node.id);
    if (rc < 0) {
        return rc;
    }
    vfs_ramfs_node_t *entry = ramfs_get(old_node.id);
    vfs_ramfs_node_t *oparent = ramfs_get(old_parent.id);
    vfs_ramfs_node_t *nparent = ramfs_get(new_parent.id);
    if (!entry || !oparent || !nparent) {
        return -22;
    }
    int *link = &oparent->first_child;
    while (*link >= 0 && *link != old_node.id) {
        vfs_ramfs_node_t *node = ramfs_get(*link);
        if (!node) {
            return -22;
        }
        link = &node->next_sibling;
    }
    if (*link != old_node.id) {
        return -22;
    }
    *link = entry->next_sibling;
    rc = copy_name(entry->name, new_leaf);
    if (rc < 0) {
        return rc;
    }
    entry->parent = new_parent.id;
    entry->next_sibling = nparent->first_child;
    nparent->first_child = old_node.id;
    ramfs_persist_if(entry);
    return 0;
}

int vfs_symlink(int pid, const char *target, const char *linkpath) {
    if (!valid_pid(pid) || !target || !linkpath) {
        return -22;
    }
    unsigned long tlen = text_len(target);
    if (tlen == 0) {
        return -22;
    }
    if (tlen >= OA_VFS_FILE_MAX) {
        return -36;
    }
    char abspath[OA_VFS_PATH_MAX];
    int rc = make_abs_path(pid, linkpath, abspath, sizeof(abspath));
    if (rc < 0) {
        return rc;
    }
    vfs_node_t parent;
    char leaf[OA_VFS_NAME_MAX + 1];
    rc = resolve_parent_node(abspath, &parent, leaf);
    if (rc < 0) {
        return rc;
    }
    if (!leaf[0]) {
        return -17;
    }
    if (vfs_node_perm(&parent, OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) <
        0) {
        return -13;
    }
    vfs_node_t existing;
    rc = node_lookup(&parent, leaf, &existing);
    if (rc == 0) {
        return -17;
    }
    if (rc != -2) {
        return rc;
    }
    vfs_node_t node;
    rc = node_create(&parent, leaf, OA_VFS_TYPE_SYMLINK, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.ops != &g_ramfs_ops) {
        return -95;
    }
    vfs_ramfs_node_t *entry = ramfs_get(node.id);
    if (!entry) {
        return -22;
    }
    rc = ramfs_reserve(entry, tlen + 1);
    if (rc < 0) {
        return rc;
    }
    memcpy(entry->data, target, tlen);
    entry->data[tlen] = 0;
    entry->size = tlen;
    ramfs_persist_if(entry);
    return 0;
}

int vfs_link(int pid, const char *oldpath, const char *newpath) {
    if (!valid_pid(pid) || !oldpath || !newpath) {
        return -22;
    }
    char oldabs[OA_VFS_PATH_MAX];
    char newabs[OA_VFS_PATH_MAX];
    int rc = make_abs_path(pid, oldpath, oldabs, sizeof(oldabs));
    if (rc < 0) {
        return rc;
    }
    rc = make_abs_path(pid, newpath, newabs, sizeof(newabs));
    if (rc < 0) {
        return rc;
    }
    vfs_node_t oldnode;
    rc = resolve_path_node(oldabs, &oldnode);
    if (rc < 0) {
        return rc;
    }
    if (oldnode.ops != &g_ramfs_ops || oldnode.type != OA_VFS_TYPE_FILE) {
        return -22;
    }
    if (vfs_node_perm(&oldnode, OA_VFS_PERM_READ) < 0) {
        return -13;
    }
    vfs_node_t newparent;
    char newleaf[OA_VFS_NAME_MAX + 1];
    rc = resolve_parent_node(newabs, &newparent, newleaf);
    if (rc < 0) {
        return rc;
    }
    if (!newleaf[0]) {
        return -17;
    }
    if (newparent.ops != &g_ramfs_ops) {
        return -95;
    }
    if (vfs_node_perm(&newparent,
                      OA_VFS_PERM_WRITE | OA_VFS_PERM_EXEC) < 0) {
        return -13;
    }
    vfs_ramfs_node_t *oldentry = ramfs_get(oldnode.id);
    vfs_ramfs_node_t *newparent_entry = ramfs_get(newparent.id);
    if (!oldentry || !newparent_entry) {
        return -22;
    }
    if (oldentry->volatile_node != newparent_entry->volatile_node) {
        return -18;
    }
    vfs_node_t existing;
    rc = node_lookup(&newparent, newleaf, &existing);
    if (rc == 0) {
        return -17;
    }
    if (rc != -2) {
        return rc;
    }
    vfs_node_t newnode;
    rc = node_create(&newparent, newleaf, OA_VFS_TYPE_FILE, &newnode);
    if (rc < 0) {
        return rc;
    }
    vfs_ramfs_node_t *entry = ramfs_get(newnode.id);
    if (!entry) {
        return -22;
    }
    entry->link_target = oldnode.id;
    ramfs_persist_if(entry);
    return 0;
}

int vfs_readlink(int pid, const char *path, char *buf, unsigned long len) {
    if (!valid_pid(pid) || !path || !buf) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int rc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (rc < 0) {
        return rc;
    }
    vfs_node_t node;
    rc = resolve_path_node(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.type != OA_VFS_TYPE_SYMLINK) {
        return -22;
    }
    if (node.ops != &g_ramfs_ops) {
        return -95;
    }
    vfs_ramfs_node_t *entry = ramfs_get(node.id);
    if (!entry || !entry->used) {
        return -2;
    }
    unsigned long n = entry->size;
    if (n > len) {
        n = len;
    }
    if (n > 0 && !entry->data) {
        return -5;
    }
    if (n > 0) {
        memcpy(buf, entry->data, n);
    }
    return (int)n;
}

int vfs_lstat(int pid, const char *path, oa_vfs_stat_t *out) {
    if (!valid_pid(pid) || !out) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    vfs_node_t node;
    int rc = resolve_path_node(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    int frc = vfs_flush_node(node.fs, node.id);
    if (frc < 0) {
        return frc;
    }
    return node_stat(&node, out);
}

static int vfs_node_chmod(vfs_node_t *node, unsigned int mode) {
    if (!node || !node->ops || !node->ops->chmod) {
        return -95;
    }
    return node->ops->chmod(node, mode);
}

static int vfs_node_chown(vfs_node_t *node, int uid, int gid, int follow) {
    if (!node || !node->ops || !node->ops->chown) {
        return -95;
    }
    return node->ops->chown(node, uid, gid, follow);
}

int vfs_chmod(int pid, const char *path, unsigned int mode) {
    if (!valid_pid(pid) || !path) {
        return -22;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    vfs_node_t node;
    int rc = resolve_path_follow(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    int frc = vfs_flush_node(node.fs, node.id);
    if (frc < 0) {
        return frc;
    }
    if (!vfs_node_owner_or_root(&node)) {
        return -1;
    }
    return vfs_node_chmod(&node, mode);
}

int vfs_fchmod(int pid, int fd, unsigned int mode) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    int frc = vfs_flush_node(file->node.fs, file->node.id);
    if (frc < 0) {
        return frc;
    }
    if (!vfs_node_owner_or_root(&file->node)) {
        return -1;
    }
    return vfs_node_chmod(&file->node, mode);
}

int vfs_chown(int pid, const char *path, int uid, int gid) {
    if (!valid_pid(pid) || !path) {
        return -22;
    }
    if (g_caller_uid != 0) {
        return -1;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    vfs_node_t node;
    int rc = resolve_path_follow(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    int frc = vfs_flush_node(node.fs, node.id);
    if (frc < 0) {
        return frc;
    }
    return vfs_node_chown(&node, uid, gid, 1);
}

int vfs_lchown(int pid, const char *path, int uid, int gid) {
    if (!valid_pid(pid) || !path) {
        return -22;
    }
    if (g_caller_uid != 0) {
        return -1;
    }
    char abspath[OA_VFS_PATH_MAX];
    int arc = make_abs_path(pid, path, abspath, sizeof(abspath));
    if (arc < 0) {
        return arc;
    }
    vfs_node_t node;
    int rc = resolve_path_node(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    return vfs_node_chown(&node, uid, gid, 0);
}

int vfs_fchown(int pid, int fd, int uid, int gid) {
    if (!valid_pid(pid) || fd < OA_VFS_FD_FIRST || fd >= OA_VFS_MAX_FDS ||
        !VFS_FDS(pid)[fd].used || !VFS_FDS(pid)[fd].ofd) {
        return -9;
    }
    if (g_caller_uid != 0) {
        return -1;
    }
    oa_vfs_ofd_t *file = VFS_FDS(pid)[fd].ofd;
    int frc = vfs_flush_node(file->node.fs, file->node.id);
    if (frc < 0) {
        return frc;
    }
    return vfs_node_chown(&file->node, uid, gid, 1);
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
    vfs_node_t node;
    int rc = resolve_path_follow(abspath, &node);
    if (rc < 0) {
        return rc;
    }
    if (node.type != OA_VFS_TYPE_DIR) {
        return -20;
    }
    if (vfs_node_perm(&node, OA_VFS_PERM_EXEC) < 0) {
        return -13;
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
