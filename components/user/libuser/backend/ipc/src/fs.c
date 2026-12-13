#include "mk.h"
#include "fs.h"
#include "fs_ipc.h"

/* fs.v1 IPC binding: the public API stays local function-call; these stubs
 * marshal it to the fs service endpoint. */

static char g_fs_cwd[FS_IPC_MAX_PATH] = "/";

static int g_fs_ep = 0;

static int fs_endpoint(void) {
    if (g_fs_ep > 0) {
        return g_fs_ep;
    }
    service_cap_handle_t handle;
    int rc = oa_service_cap_request("vfs", 1, 0, &handle);
    if (rc < 0) {
        return rc;
    }
    if (handle.binding != SERVICE_BINDING_IPC || handle.endpoint <= 0) {
        return -95;
    }
    g_fs_ep = handle.endpoint;
    return g_fs_ep;
}

static inline long fs_call(mk_msg_t *msg) {
    int ep = fs_endpoint();
    if (ep < 0) {
        return ep;
    }
    return mk_ipc_call(ep, msg);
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

static void fs_msg_put_path(mk_msg_t *msg, int first, const char *path) {
    unsigned char *dst = (unsigned char *)&msg->words[first];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - first) * sizeof(unsigned long);
    unsigned long i = 0;
    while (path[i] && i + 1 < cap) {
        dst[i] = (unsigned char)path[i];
        i++;
    }
    dst[i] = 0;
}

long fs_open(const char *path, int flags) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_OPEN;
    msg.words[0] = (unsigned long)flags;
    fs_msg_put_path(&msg, 1, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_read(int fd, void *buf, unsigned long len) {
    unsigned long total = 0;
    while (total < len) {
        unsigned long want = len - total;
        if (want > FS_IPC_READ_CHUNK) {
            want = FS_IPC_READ_CHUNK;
        }
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = FS_IPC_OP_READ;
        msg.words[0] = (unsigned long)fd;
        msg.words[1] = want;
        long rc = fs_call(&msg);
        if (rc < 0) {
            return total ? (long)total : rc;
        }
        if (msg.code < 0) {
            return total ? (long)total : (long)msg.code;
        }
        unsigned long n = msg.words[0];
        if (n == 0) {
            break;
        }
        if (n > want) {
            n = want;
        }
        memcpy((unsigned char *)buf + total, &msg.words[1], n);
        total += n;
        if (n < want) {
            break;
        }
    }
    return (long)total;
}

long fs_write_raw(int fd, const void *buf, unsigned long len) {
    unsigned long total = 0;
    while (total < len) {
        unsigned long want = len - total;
        if (want > FS_IPC_WRITE_CHUNK) {
            want = FS_IPC_WRITE_CHUNK;
        }
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = FS_IPC_OP_WRITE;
        msg.words[0] = (unsigned long)fd;
        msg.words[1] = want;
        memcpy(&msg.words[2], (const unsigned char *)buf + total, want);
        long rc = fs_call(&msg);
        if (rc < 0) {
            return total ? (long)total : rc;
        }
        if (msg.code < 0) {
            return total ? (long)total : (long)msg.code;
        }
        unsigned long n = msg.words[0];
        if (n == 0) {
            break;
        }
        total += n;
        if (n < want) {
            break;
        }
    }
    return (long)total;
}

long fs_write(int fd, const void *buf, unsigned long len) {
    return fs_write_raw(fd, buf, len);
}

long fs_lseek(int fd, long offset, int whence) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_LSEEK;
    msg.words[0] = (unsigned long)fd;
    msg.words[1] = (unsigned long)offset;
    msg.words[2] = (unsigned long)whence;
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_close(int fd) {
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_CLOSE;
    msg.words[0] = (unsigned long)fd;
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_stat(const char *path, fs_stat_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_STAT;
    fs_msg_put_path(&msg, 0, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    out->type = (int)msg.words[0];
    out->size = msg.words[1];
    return 0;
}

long fs_readdir(const char *path, unsigned long cursor, fs_dirent_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_READDIR;
    msg.words[0] = cursor;
    fs_msg_put_path(&msg, 1, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    out->type = (int)msg.words[0];
    if (out->type == 0) {
        return 0;
    }
    unsigned long n = msg.words[1];
    if (n > FS_NAME_MAX) {
        n = FS_NAME_MAX;
    }
    memcpy(out->name, &msg.words[2], n);
    out->name[n] = 0;
    return 1;
}

long fs_mkdir(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_MKDIR;
    fs_msg_put_path(&msg, 0, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_unlink(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 ||
        !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = FS_IPC_OP_UNLINK;
    fs_msg_put_path(&msg, 0, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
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
