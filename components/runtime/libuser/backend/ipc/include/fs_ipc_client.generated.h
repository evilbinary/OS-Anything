/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from fs.ipc; do not edit.
 */

#include "oa_ipc.h"

#include "fs_ipc_wire.generated.h"

long fs_open(const char *path, int flags) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_open(&msg, flags, abs);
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
        if (want > 40) {
            want = 40;
        }
        oa_ipc_msg_t msg;
        fs_ipc_encode_read(&msg, fd, want);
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
        __builtin_memcpy((unsigned char *)buf + total,
               &msg.words[1], n);
        total += n;
        if (n < want) {
            break;
        }
    }
    return (long)total;
}

long fs_write(int fd, const void *data, unsigned long len) {
    unsigned long total = 0;
    while (total < len) {
        unsigned long want = len - total;
        if (want > 32) {
            want = 32;
        }
        oa_ipc_msg_t msg;
        fs_ipc_encode_write(&msg, fd, want, (const unsigned char *)data + total);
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
        total += n;
        if (n < want) {
            break;
        }
    }
    return (long)total;
}

long fs_lseek(int fd, long offset, int whence) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_lseek(&msg, fd, offset, whence);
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
    oa_ipc_msg_t msg;
    fs_ipc_encode_close(&msg, fd);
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
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_stat(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    out->type = (int)msg.words[0];
    out->size = (unsigned long)msg.words[1];
    out->mode = (unsigned int)msg.words[2];
    out->uid = (unsigned int)msg.words[3];
    out->gid = (unsigned int)msg.words[4];
    return 0;
}

long fs_readdir(const char *path, unsigned long cursor, fs_dirent_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_readdir(&msg, cursor, abs);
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
    __builtin_memcpy(out->name, &msg.words[2], n);
    out->name[n] = 0;
    return 1;
}

long fs_mkdir(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_mkdir(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_unlink(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_unlink(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_rmdir(const char *path) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_rmdir(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_dup(int fd) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_dup(&msg, fd);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_dup2(int oldfd, int newfd) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_dup2(&msg, oldfd, newfd);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_ipc_clone_proc(int parent_pid) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_clone_proc(&msg, parent_pid);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ftruncate(int fd, unsigned long len) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_ftruncate(&msg, fd, len);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_rename_begin(const char *oldpath) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(oldpath, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_rename_begin(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_rename_commit(const char *newpath) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(newpath, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_rename_commit(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_symlink_target(const char *target) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_symlink_target(&msg, target);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_symlink_create(const char *linkpath) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(linkpath, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_symlink_create(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_link_old(const char *oldpath) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(oldpath, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_link_old(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_link_new(const char *newpath) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(newpath, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_link_new(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_readlink(const char *path, char *out, unsigned long out_max) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_readlink(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    if (!out || out_max == 0) {
        return -22;
    }
    unsigned long n = msg.words[0];
    if (n >= out_max) {
        n = out_max - 1;
    }
    if (n > 71) {
        n = 71;
    }
    __builtin_memcpy(out, &msg.words[1], n);
    out[n] = 0;
    return (long)n;
}

long fs_ipc_lstat(const char *path, fs_stat_t *out) {
    if (!out) {
        return FS_EINVAL;
    }
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 0)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_lstat(&msg, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    out->type = (int)msg.words[0];
    out->size = (unsigned long)msg.words[1];
    out->mode = (unsigned int)msg.words[2];
    out->uid = (unsigned int)msg.words[3];
    out->gid = (unsigned int)msg.words[4];
    return 0;
}

long fs_chmod(const char *path, unsigned int mode) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 1)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_chmod(&msg, mode, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_fchmod(int fd, unsigned int mode) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_fchmod(&msg, fd, mode);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_chown(const char *path, int uid, int gid) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 2)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_chown(&msg, uid, gid, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_lchown(const char *path, int uid, int gid) {
    char abs[FS_IPC_MAX_PATH];
    if (fs_normalize(path, abs, sizeof(abs)) != 0 || !fs_msg_path_fits(abs, 2)) {
        return FS_EINVAL;
    }
    oa_ipc_msg_t msg;
    fs_ipc_encode_lchown(&msg, uid, gid, abs);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_fchown(int fd, int uid, int gid) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_fchown(&msg, fd, uid, gid);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_fsync(int fd) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_fsync(&msg, fd);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_bulk_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_bulk_attach(&msg, magic, version, cap);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long fs_ipc_bulk_write(int fd, unsigned long len) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_bulk_write(&msg, fd, len);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_ipc_bulk_read(int fd, unsigned long len) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_bulk_read(&msg, fd, len);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long fs_ipc_bulk_info(void) {
    oa_ipc_msg_t msg;
    fs_ipc_encode_bulk_info(&msg);
    long rc = fs_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
