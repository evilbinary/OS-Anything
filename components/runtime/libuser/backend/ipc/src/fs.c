#include "mk.h"
#include "fs.h"
#include "fs_ipc.h"
#include "fs_bulk.h"
#include "fs_ipc_wire.generated.h"

/* fs.v1 IPC binding: the public API stays local function-call; these stubs
 * marshal it to the fs service endpoint. */

static char g_fs_cwd[FS_IPC_MAX_PATH] = "/";

static int g_fs_ep = 0;
static oa_iface_t g_fs_iface;

static int fs_ensure(void) {
    if (g_fs_iface.ops) {
        return 0;
    }
    int rc = oa_service_open("vfs", 1, 0, &g_fs_iface);
    if (rc < 0) {
        return rc;
    }
    if (!g_fs_iface.ops) {
        return -95;
    }
    g_fs_ep = (int)(unsigned long)g_fs_iface.ctx;
    return g_fs_ep > 0 ? 0 : -95;
}

static int fs_endpoint(void) {
    int rc = fs_ensure();
    if (rc < 0) {
        return rc;
    }
    return g_fs_ep;
}

static inline long fs_call(mk_msg_t *msg) {
    int ep = fs_endpoint();
    if (ep < 0) {
        return ep;
    }
    long rc = mk_ipc_call(ep, msg);
    if (rc == MK_EPIPE || rc == MK_EINVAL) {
        g_fs_iface.ops = 0;
        g_fs_ep = 0;
        ep = fs_endpoint();
        if (ep > 0) {
            rc = mk_ipc_call(ep, msg);
        }
    }
    return rc;
}

static unsigned long fs_str_len(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int fs_normalize(const char *path, char *out, unsigned long max) {
    if (!path || max < 2) {
        return -1;
    }
    char tmp[FS_IPC_MAX_PATH * 2];
    unsigned long tlen = 0;
    if (path[0] != '/') {
        while (g_fs_cwd[tlen] && tlen + 1 < sizeof(tmp)) {
            tmp[tlen] = g_fs_cwd[tlen];
            tlen++;
        }
    }
    if (tlen == 0 || tmp[tlen - 1] != '/') {
        if (tlen + 1 >= sizeof(tmp)) {
            return -1;
        }
        tmp[tlen++] = '/';
    }
    unsigned long plen = fs_str_len(path);
    if (tlen + plen >= sizeof(tmp)) {
        return -1;
    }
    memcpy(tmp + tlen, path, plen + 1);

    unsigned long olen = 1;
    out[0] = '/';
    out[1] = 0;
    const char *p = tmp;
    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            break;
        }
        const char *start = p;
        while (*p && *p != '/') {
            p++;
        }
        unsigned long n = (unsigned long)(p - start);
        if (n == 1 && start[0] == '.') {
            continue;
        }
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            while (olen > 1 && out[olen - 1] != '/') {
                olen--;
            }
            if (olen > 1) {
                olen--;
            }
            out[olen] = 0;
            continue;
        }
        if (olen > 1) {
            if (olen + 1 >= max) {
                return -1;
            }
            out[olen++] = '/';
        }
        if (olen + n >= max) {
            return -1;
        }
        memcpy(out + olen, start, n);
        olen += n;
        out[olen] = 0;
    }
    return 0;
}

static int fs_msg_path_fits(const char *path, int first) {
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - first) * sizeof(unsigned long);
    return fs_str_len(path) + 1 <= cap;
}

#include "fs_ipc_client.generated.h"

static long g_fs_bulk_id = -1;
static unsigned char *g_fs_bulk_page;
static int g_fs_bulk_state;

static long fs_bulk_ensure(void) {
    if (g_fs_bulk_state > 0 && g_fs_bulk_page) {
        return 0;
    }
    if (g_fs_bulk_state < 0) {
        return g_fs_bulk_state;
    }
    if (fs_endpoint() < 0) {
        return -1;
    }
    long id = mk_shm_create(FS_IPC_BULK_SHM_SIZE,
                            MK_SHM_READ | MK_SHM_WRITE);
    if (id <= 0) {
        g_fs_bulk_state = -1;
        return -1;
    }
    long mapped = mk_shm_map(id, 0, MK_SHM_READ | MK_SHM_WRITE);
    if (mapped <= 0) {
        g_fs_bulk_state = -1;
        return -1;
    }
    long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)id);
    if (token <= 0) {
        g_fs_bulk_state = -1;
        return -1;
    }
    g_fs_bulk_id = id;
    g_fs_bulk_page = (unsigned char *)(unsigned long)mapped;
    long rc = fs_ipc_bulk_attach(FS_IPC_BULK_MAGIC, FS_IPC_BULK_VERSION,
                                 (unsigned int)token);
    if (rc < 0) {
        g_fs_bulk_page = 0;
        g_fs_bulk_state = -1;
        return -1;
    }
    g_fs_bulk_state = 1;
    return 0;
}

static int fs_bulk_stale(long rc) {
    return rc == -2 || rc == MK_EPIPE;
}

static long fs_bulk_reconnect(void) {
    long old_id = g_fs_bulk_id;
    fs_bulk_reset();
    if (old_id > 0) {
        (void)mk_shm_destroy(old_id);
    }
    return fs_bulk_ensure();
}

long fs_bulk_write(int fd, const void *buf, unsigned long len) {
    if (len == 0) {
        return 0;
    }
    if (len <= FS_IPC_WRITE_CHUNK || fs_bulk_ensure() != 0) {
        return fs_write(fd, buf, len);
    }
    const unsigned char *src = (const unsigned char *)buf;
    unsigned long total = 0;
    while (total < len) {
        unsigned long chunk = len - total;
        if (chunk > FS_IPC_BULK_SHM_SIZE) {
            chunk = FS_IPC_BULK_SHM_SIZE;
        }
        memcpy(g_fs_bulk_page, src + total, chunk);
        long n = fs_ipc_bulk_write(fd, chunk);
        if (fs_bulk_stale(n) && fs_bulk_reconnect() == 0) {
            memcpy(g_fs_bulk_page, src + total, chunk);
            n = fs_ipc_bulk_write(fd, chunk);
        }
        if (n <= 0) {
            return total > 0 ? (long)total : n;
        }
        total += (unsigned long)n;
        if ((unsigned long)n < chunk) {
            break;
        }
    }
    return (long)total;
}

long fs_bulk_fat_info(unsigned int out[8]) {
    if (!out) {
        return -22;
    }
    if (fs_bulk_ensure() != 0) {
        return -1;
    }
    long rc = fs_ipc_bulk_info();
    if (rc < 0) {
        return rc;
    }
    memcpy(out, g_fs_bulk_page, 8 * sizeof(unsigned int));
    return 0;
}

void fs_bulk_reset(void) {
    if (g_fs_bulk_state > 0 && g_fs_bulk_page) {
        (void)mk_munmap((long)(unsigned long)g_fs_bulk_page,
                        FS_IPC_BULK_SHM_SIZE);
    }
    g_fs_bulk_id = -1;
    g_fs_bulk_page = 0;
    g_fs_bulk_state = 0;
}

long fs_bulk_read(int fd, void *buf, unsigned long len) {
    if (len == 0) {
        return 0;
    }
    if (len <= FS_IPC_READ_CHUNK || fs_bulk_ensure() != 0) {
        return fs_read(fd, buf, len);
    }
    unsigned char *dst = (unsigned char *)buf;
    unsigned long total = 0;
    while (total < len) {
        unsigned long chunk = len - total;
        if (chunk > FS_IPC_BULK_SHM_SIZE) {
            chunk = FS_IPC_BULK_SHM_SIZE;
        }
        long n = fs_ipc_bulk_read(fd, chunk);
        if (fs_bulk_stale(n) && fs_bulk_reconnect() == 0) {
            n = fs_ipc_bulk_read(fd, chunk);
        }
        if (n <= 0) {
            return total > 0 ? (long)total : n;
        }
        if ((unsigned long)n > chunk) {
            n = (long)chunk;
        }
        memcpy(dst + total, g_fs_bulk_page, (unsigned long)n);
        total += (unsigned long)n;
        if ((unsigned long)n < chunk) {
            break;
        }
    }
    return (long)total;
}

long fs_write_raw(int fd, const void *buf, unsigned long len) {
    return fs_write(fd, buf, len);
}

long fs_chdir(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0) {
        return FS_EINVAL;
    }
    fs_stat_t st;
    long rc = fs_stat(abs, &st);
    if (rc < 0) {
        return rc;
    }
    if (st.type != FS_TYPE_DIR) {
        return FS_ENOTDIR;
    }
    unsigned long len = fs_str_len(abs);
    if (len + 1 > sizeof(g_fs_cwd)) {
        return FS_ERANGE;
    }
    memcpy(g_fs_cwd, abs, len + 1);
    return 0;
}

long fs_getcwd(char *buf, unsigned long len) {
    if (!buf) {
        return FS_EINVAL;
    }
    unsigned long n = fs_str_len(g_fs_cwd);
    if (n + 1 > len) {
        return FS_ERANGE;
    }
    memcpy(buf, g_fs_cwd, n + 1);
    return (long)n;
}

long fs_abs_path(const char *path, char *out, unsigned long max) {
    if (!path || !out || max < 2) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0) {
        return FS_EINVAL;
    }
    unsigned long n = fs_str_len(abs);
    if (n + 1 > max) {
        return FS_ERANGE;
    }
    memcpy(out, abs, n + 1);
    return 0;
}

long fs_rename(const char *oldpath, const char *newpath) {
    char oldabs[FS_IPC_MAX_PATH];
    char newabs[FS_IPC_MAX_PATH];
    if (fs_normalize(oldpath, oldabs, sizeof(oldabs)) != 0 ||
        fs_normalize(newpath, newabs, sizeof(newabs)) != 0) {
        return FS_EINVAL;
    }
    long rc = fs_ipc_rename_begin(oldabs);
    if (rc < 0) {
        return rc;
    }
    return fs_ipc_rename_commit(newabs);
}

long fs_symlink(const char *target, const char *linkpath) {
    if (!target || !linkpath) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(linkpath, abs, sizeof(abs)) != 0) {
        return FS_EINVAL;
    }
    long rc = fs_ipc_symlink_target(target);
    if (rc < 0) {
        return rc;
    }
    return fs_ipc_symlink_create(abs);
}

long fs_link(const char *oldpath, const char *newpath) {
    char oldabs[FS_IPC_MAX_PATH];
    char newabs[FS_IPC_MAX_PATH];
    if (fs_normalize(oldpath, oldabs, sizeof(oldabs)) != 0 ||
        fs_normalize(newpath, newabs, sizeof(newabs)) != 0) {
        return FS_EINVAL;
    }
    long rc = fs_ipc_link_old(oldabs);
    if (rc < 0) {
        return rc;
    }
    return fs_ipc_link_new(newabs);
}

long fs_readlink(const char *path, char *buf, unsigned long len) {
    if (!buf || len == 0) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0) {
        return FS_EINVAL;
    }
    return fs_ipc_readlink(abs, buf, len);
}

long fs_lstat(const char *path, fs_stat_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0) {
        return FS_EINVAL;
    }
    return fs_ipc_lstat(abs, out);
}

static long fs_iface_open(void *ctx, const char *path, int flags) {
    (void)ctx;
    return fs_open(path, flags);
}

static long fs_iface_read(void *ctx, int fd, void *buf, unsigned long len) {
    (void)ctx;
    return fs_read(fd, buf, len);
}

static long fs_iface_write(void *ctx, int fd, const void *buf,
                           unsigned long len) {
    (void)ctx;
    return fs_write(fd, buf, len);
}

static long fs_iface_lseek(void *ctx, int fd, long offset, int whence) {
    (void)ctx;
    return fs_lseek(fd, offset, whence);
}

static long fs_iface_close(void *ctx, int fd) {
    (void)ctx;
    return fs_close(fd);
}

static long fs_iface_stat(void *ctx, const char *path, fs_stat_t *out) {
    (void)ctx;
    return fs_stat(path, out);
}

static long fs_iface_readdir(void *ctx, const char *path, unsigned long cursor,
                             fs_dirent_t *out) {
    (void)ctx;
    return fs_readdir(path, cursor, out);
}

static long fs_iface_mkdir(void *ctx, const char *path) {
    (void)ctx;
    return fs_mkdir(path);
}

static long fs_iface_unlink(void *ctx, const char *path) {
    (void)ctx;
    return fs_unlink(path);
}

static long fs_iface_chdir(void *ctx, const char *path) {
    (void)ctx;
    return fs_chdir(path);
}

static long fs_iface_getcwd(void *ctx, char *buf, unsigned long len) {
    (void)ctx;
    return fs_getcwd(buf, len);
}

const fs_ops_t fs_ipc_ops = {
    .open = fs_iface_open,
    .read = fs_iface_read,
    .write = fs_iface_write,
    .lseek = fs_iface_lseek,
    .close = fs_iface_close,
    .stat = fs_iface_stat,
    .readdir = fs_iface_readdir,
    .mkdir = fs_iface_mkdir,
    .unlink = fs_iface_unlink,
    .chdir = fs_iface_chdir,
    .getcwd = fs_iface_getcwd,
};
