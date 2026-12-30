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
#include "fs_ipc_wire.generated.h"
#include "fat32.h"
#include "runtime.h"
#include "service_client.h"
#include "vfs.h"

#include <string.h>

#define VFS_CLIENT_MAX 16

static int g_clients[VFS_CLIENT_MAX];
static int g_client_count;

typedef struct {
    int used;
    int pid;
    char first[FS_IPC_MAX_PATH];
} vfs_pending_path_t;

static vfs_pending_path_t g_pending_paths[VFS_CLIENT_MAX];

static void bulk_session_release(long pid);

static int text_eq(const char *a, const char *b, int n) {
    for (int i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
    }
    return 1;
}

static int task_line_field(const char *line, long len, int index,
                           char *out, long max) {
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
    if (n <= 0 || max <= 0) {
        return -1;
    }
    long w = 0;
    while (w < n && w + 1 < max) {
        out[w] = line[start + w];
        w++;
    }
    out[w] = 0;
    return 0;
}

static int task_alive(int pid) {
    char buf[2048];
    long n = rt_task_info(buf, sizeof(buf));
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
        if (task_line_field(buf + start, end - start, 3,
                            state, sizeof(state)) != 0) {
            return 0;
        }
        return !(text_eq(state, "dead", 4) && state[4] == 0);
    }
    return 0;
}

static int task_parent(int pid) {
    char buf[2048];
    long n = rt_task_info(buf, sizeof(buf));
    if (n <= 0) {
        return -1;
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
        char field[12];
        if (task_line_field(buf + start, end - start, 1, field,
                            sizeof(field)) != 0) {
            return -1;
        }
        long ppid = 0;
        for (int k = 0; field[k]; k++) {
            if (field[k] < '0' || field[k] > '9') {
                return -1;
            }
            ppid = ppid * 10 + (field[k] - '0');
        }
        return (int)ppid;
    }
    return -1;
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
            bulk_session_release(pid);
            for (int k = 0; k < VFS_CLIENT_MAX; k++) {
                if (g_pending_paths[k].used && g_pending_paths[k].pid == pid) {
                    g_pending_paths[k].used = 0;
                    g_pending_paths[k].pid = 0;
                    g_pending_paths[k].first[0] = 0;
                }
            }
            char line[48];
            unsigned long n = 0;
            static const char prefix[] = "[vfs] client gone pid=";
            for (unsigned long i = 0; prefix[i] && n + 2 < sizeof(line); i++) {
                line[n++] = prefix[i];
            }
            char digits[16];
            unsigned long d = 0;
            unsigned long value = (unsigned long)pid;
            if (value == 0) {
                digits[d++] = '0';
            }
            while (value > 0 && d < sizeof(digits)) {
                digits[d++] = (char)('0' + value % 10);
                value /= 10;
            }
            while (d > 0 && n + 2 < sizeof(line)) {
                line[n++] = digits[--d];
            }
            line[n++] = '\n';
            (void)rt_console_write_async(line, n);
            for (int j = i; j + 1 < g_client_count; j++) {
                g_clients[j] = g_clients[j + 1];
            }
            g_client_count--;
        } else {
            i++;
        }
    }
}

static int rights_have(const oa_ipc_msg_t *msg, unsigned int need) {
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

static void op_open(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, (unsigned int)open_rights(msg->words[0]))) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_open_path(msg, path, sizeof(path));
    long fd = vfs_open((int)msg->from, path, (int)msg->words[0]);
    if (fd < 0) {
        msg->code = fd;
        return;
    }
    msg->words[0] = (unsigned long)fd;
}

static void op_read(oa_ipc_msg_t *msg) {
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

static void op_write(oa_ipc_msg_t *msg) {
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

static void op_lseek(oa_ipc_msg_t *msg) {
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

static void op_close(oa_ipc_msg_t *msg) {
    long rc = vfs_close((int)msg->from, (int)msg->words[0]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_stat(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_stat_path(msg, path, sizeof(path));
    oa_vfs_stat_t st;
    long rc = vfs_stat((int)msg->from, path, &st);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)st.type;
    msg->words[1] = (unsigned long)st.size;
    msg->words[2] = (unsigned long)st.mode;
    msg->words[3] = (unsigned long)st.uid;
    msg->words[4] = (unsigned long)st.gid;
}

static void op_readdir(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_readdir_path(msg, path, sizeof(path));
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
    fs_ipc_put_string(msg, 2, entry.name, 32);
}

static void op_mkdir(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_mkdir_path(msg, path, sizeof(path));
    long rc = vfs_mkdir((int)msg->from, path);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_unlink(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_unlink_path(msg, path, sizeof(path));
    long rc = vfs_unlink((int)msg->from, path);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_rmdir(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_rmdir_path(msg, path, sizeof(path));
    long rc = vfs_rmdir((int)msg->from, path);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_dup(oa_ipc_msg_t *msg) {
    if (!(msg->rights & (FS_RIGHT_READ | FS_RIGHT_WRITE))) {
        msg->code = -13;
        return;
    }
    long rc = vfs_dup((int)msg->from, (int)msg->from, (int)msg->words[0]);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
}

static void op_dup2(oa_ipc_msg_t *msg) {
    if (!(msg->rights & (FS_RIGHT_READ | FS_RIGHT_WRITE))) {
        msg->code = -13;
        return;
    }
    long rc = vfs_dup2((int)msg->from, (int)msg->words[0],
                       (int)msg->words[1]);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
}

static void op_clone_proc(oa_ipc_msg_t *msg) {
    if (!(msg->rights & (FS_RIGHT_READ | FS_RIGHT_WRITE))) {
        msg->code = -13;
        return;
    }
    int child = (int)msg->from;
    int parent = (int)msg->words[0];
    if (child <= 0 || parent <= 0 || parent == child ||
        !task_alive(parent) || task_parent(child) != parent) {
        msg->code = -22;
        return;
    }
    long rc = vfs_clone_process(parent, child);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_ftruncate(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_WRITE)) {
        msg->code = -13;
        return;
    }
    long rc = vfs_ftruncate((int)msg->from, (int)msg->words[0],
                            (unsigned long)msg->words[1]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static vfs_pending_path_t *pending_path_for(int pid) {
    for (int i = 0; i < VFS_CLIENT_MAX; i++) {
        if (g_pending_paths[i].used && g_pending_paths[i].pid == pid) {
            return &g_pending_paths[i];
        }
    }
    for (int i = 0; i < VFS_CLIENT_MAX; i++) {
        if (!g_pending_paths[i].used) {
            g_pending_paths[i].used = 1;
            g_pending_paths[i].pid = pid;
            g_pending_paths[i].first[0] = 0;
            return &g_pending_paths[i];
        }
    }
    return 0;
}

static void op_rename_begin(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    vfs_pending_path_t *pending = pending_path_for((int)msg->from);
    if (!pending) {
        msg->code = -12;
        return;
    }
    fs_ipc_decode_rename_begin_oldpath(msg, pending->first,
                                       sizeof(pending->first));
    msg->code = 0;
}

static void op_rename_commit(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    vfs_pending_path_t *pending = pending_path_for((int)msg->from);
    char newpath[FS_IPC_MAX_PATH];
    fs_ipc_decode_rename_commit_newpath(msg, newpath, sizeof(newpath));
    if (!pending || !pending->first[0]) {
        msg->code = -22;
        return;
    }
    long rc = vfs_rename((int)msg->from, pending->first, newpath);
    pending->first[0] = 0;
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_symlink_target(oa_ipc_msg_t *msg) {
    vfs_pending_path_t *pending = pending_path_for((int)msg->from);
    if (!pending) {
        msg->code = -12;
        return;
    }
    fs_ipc_decode_symlink_target_target(msg, pending->first,
                                         sizeof(pending->first));
    msg->code = 0;
}

static void op_symlink_create(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    vfs_pending_path_t *pending = pending_path_for((int)msg->from);
    char linkpath[FS_IPC_MAX_PATH];
    fs_ipc_decode_symlink_create_linkpath(msg, linkpath, sizeof(linkpath));
    if (!pending || !pending->first[0]) {
        msg->code = -22;
        return;
    }
    long rc = vfs_symlink((int)msg->from, pending->first, linkpath);
    pending->first[0] = 0;
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_link_old(oa_ipc_msg_t *msg) {
    vfs_pending_path_t *pending = pending_path_for((int)msg->from);
    if (!pending) {
        msg->code = -12;
        return;
    }
    fs_ipc_decode_link_old_oldpath(msg, pending->first, sizeof(pending->first));
    msg->code = 0;
}

static void op_link_new(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    vfs_pending_path_t *pending = pending_path_for((int)msg->from);
    char newpath[FS_IPC_MAX_PATH];
    fs_ipc_decode_link_new_newpath(msg, newpath, sizeof(newpath));
    if (!pending || !pending->first[0]) {
        msg->code = -22;
        return;
    }
    long rc = vfs_link((int)msg->from, pending->first, newpath);
    pending->first[0] = 0;
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_readlink(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_readlink_path(msg, path, sizeof(path));
    char target[72];
    long rc = vfs_readlink((int)msg->from, path, target, 71);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    if (rc > 71) {
        rc = 71;
    }
    target[rc] = 0;
    msg->words[0] = (unsigned long)rc;
    fs_ipc_put_string(msg, 1, target, 72);
}

static void op_lstat(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_READ)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_lstat_path(msg, path, sizeof(path));
    oa_vfs_stat_t st;
    long rc = vfs_lstat((int)msg->from, path, &st);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)st.type;
    msg->words[1] = (unsigned long)st.size;
    msg->words[2] = (unsigned long)st.mode;
    msg->words[3] = (unsigned long)st.uid;
    msg->words[4] = (unsigned long)st.gid;
}

static void op_chmod(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_chmod_path(msg, path, sizeof(path));
    long rc = vfs_chmod((int)msg->from, path,
                        (unsigned int)msg->words[0]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_fchmod(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    long rc = vfs_fchmod((int)msg->from, (int)msg->words[0],
                         (unsigned int)msg->words[1]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_chown(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_chown_path(msg, path, sizeof(path));
    long rc = vfs_chown((int)msg->from, path, (int)msg->words[0],
                        (int)msg->words[1]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_lchown(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    char path[FS_IPC_MAX_PATH];
    fs_ipc_decode_lchown_path(msg, path, sizeof(path));
    long rc = vfs_lchown((int)msg->from, path, (int)msg->words[0],
                         (int)msg->words[1]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_fchown(oa_ipc_msg_t *msg) {
    if (!rights_have(msg, FS_RIGHT_META)) {
        msg->code = -13;
        return;
    }
    long rc = vfs_fchown((int)msg->from, (int)msg->words[0],
                         (int)msg->words[1], (int)msg->words[2]);
    if (rc < 0) {
        msg->code = rc;
    }
}

static void op_fsync(oa_ipc_msg_t *msg) {
    if (!(msg->rights & (FS_RIGHT_READ | FS_RIGHT_WRITE))) {
        msg->code = -13;
        return;
    }
    long rc = vfs_fsync((int)msg->from, (int)msg->words[0]);
    if (rc < 0) {
        msg->code = rc;
    }
}

typedef struct {
    int used;
    long pid;
    long shm_id;
    unsigned int shm_token;
    unsigned char *page;
    unsigned long va;
} fs_bulk_session_t;

static fs_bulk_session_t g_bulk_sessions[VFS_CLIENT_MAX];

static fs_bulk_session_t *bulk_session_find(long pid) {
    for (int i = 0; i < VFS_CLIENT_MAX; i++) {
        if (g_bulk_sessions[i].used && g_bulk_sessions[i].pid == pid) {
            return &g_bulk_sessions[i];
        }
    }
    return 0;
}

static void bulk_session_release(long pid) {
    fs_bulk_session_t *s = bulk_session_find(pid);
    if (!s) {
        return;
    }
    if (s->shm_id > 0 && s->va != 0) {
        (void)rt_shm_unmap(s->shm_id, s->va);
    }
    memset(s, 0, sizeof(*s));
}

static void op_bulk_attach(oa_ipc_msg_t *msg) {
    if (msg->words[0] != FS_IPC_BULK_MAGIC ||
        msg->words[1] != FS_IPC_BULK_VERSION || msg->cap == 0) {
        msg->code = -FS_EINVAL;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (rt_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != OA_CAP_OBJ_SHM) {
        msg->code = -FS_EINVAL;
        return;
    }
    fs_bulk_session_t *s = bulk_session_find(msg->from);
    if (!s) {
        for (int i = 0; i < VFS_CLIENT_MAX; i++) {
            if (!g_bulk_sessions[i].used) {
                s = &g_bulk_sessions[i];
                break;
            }
        }
    }
    if (!s) {
        msg->code = -12;
        return;
    }
    if (s->used && s->shm_id > 0 && s->va != 0) {
        (void)rt_shm_unmap(s->shm_id, s->va);
    }
    memset(s, 0, sizeof(*s));
    long mapped = rt_shm_map(object, 0, OA_SHM_READ | OA_SHM_WRITE);
    if (mapped <= 0) {
        msg->code = -12;
        return;
    }
    unsigned long va = (unsigned long)mapped;
    s->used = 1;
    s->pid = msg->from;
    s->shm_id = (long)object;
    s->shm_token = msg->cap;
    s->page = (unsigned char *)(unsigned long)va;
    s->va = va;
    msg->code = 0;
}

static void op_bulk_write(oa_ipc_msg_t *msg) {
    fs_bulk_session_t *s = bulk_session_find(msg->from);
    if (!s || !s->page) {
        msg->code = -2;
        return;
    }
    int fd = (int)msg->words[0];
    unsigned long len = msg->words[1];
    if (len == 0 || len > FS_IPC_BULK_SHM_SIZE) {
        msg->code = -FS_EINVAL;
        return;
    }
    long n = vfs_write((int)msg->from, fd, s->page, len);
    if (n < 0) {
        msg->code = n;
        return;
    }
    msg->words[0] = (unsigned long)n;
}

static void op_bulk_read(oa_ipc_msg_t *msg) {
    fs_bulk_session_t *s = bulk_session_find(msg->from);
    if (!s || !s->page) {
        msg->code = -2;
        return;
    }
    int fd = (int)msg->words[0];
    unsigned long len = msg->words[1];
    if (len == 0 || len > FS_IPC_BULK_SHM_SIZE) {
        msg->code = -FS_EINVAL;
        return;
    }
    long n = vfs_read((int)msg->from, fd, s->page, len);
    if (n < 0) {
        msg->code = n;
        return;
    }
    msg->words[0] = (unsigned long)n;
}

static void op_bulk_info(oa_ipc_msg_t *msg) {
    fs_bulk_session_t *s = bulk_session_find(msg->from);
    if (!s || !s->page) {
        msg->code = -2;
        return;
    }
    unsigned int info[8];
    if (fat32_info(info) != 0) {
        msg->code = -5;
        return;
    }
    memcpy(s->page, info, sizeof(info));
    msg->code = 0;
}

typedef struct {
    unsigned int op;
    void (*fn)(oa_ipc_msg_t *msg);
} fs_ipc_op_t;

#include "fs_ipc_dispatch.generated.h"

static void handle_request(oa_ipc_msg_t *msg) {
    vfs_set_caller_uid(msg->uid);
    client_remember((int)msg->from);
    client_reap();
    msg->code = 0;
    for (unsigned int i = 0; i < FS_IPC_DISPATCH_COUNT; i++) {
        if (g_fs_ipc_dispatch[i].op == (unsigned int)msg->label) {
            g_fs_ipc_dispatch[i].fn(msg);
            return;
        }
    }
    msg->code = -FS_EINVAL;
}

#define VFS_MOUNT_RETRY_MS 100
#define VFS_MOUNT_RETRY_DEADLINE_MS 7000

int main(void) {
    long start_ms = rt_monotonic_ms();
    if (vfs_init() != 0) {
        rt_console_puts("[vfs] init failed\n");
        rt_exit(1);
    }

    /* The USB card reader may still be enumerating when VFS starts.  Keep the
     * VFS endpoint unpublished until the configured root is mounted so init
     * does not try to load /bin from an empty namespace. */
    for (int attempt = 0; attempt < 80 && !vfs_mount_ready(); attempt++) {
        long now_ms = rt_monotonic_ms();
        if (start_ms > 0 && now_ms > 0 &&
            now_ms - start_ms >= VFS_MOUNT_RETRY_DEADLINE_MS) {
            break;
        }
        rt_sleep(VFS_MOUNT_RETRY_MS);
        (void)vfs_mount_retry();
    }
    if (!vfs_mount_ready()) {
        rt_console_puts("[vfs] root mount wait timeout\n");
    }

    rt_console_puts("[vfs] microkernel vfs online\n");
    oa_service_register("vfs", 1, OA_EP_VFS);

    oa_ipc_msg_t msg;
    for (;;) {
        if (rt_ipc_recv(OA_EP_VFS, &msg) < 0) {
            break;
        }
        handle_request(&msg);
        msg.label = OA_IPC_OP_REPLY;
        rt_ipc_reply(&msg);
    }
    rt_exit(1);
    return 0;
}
