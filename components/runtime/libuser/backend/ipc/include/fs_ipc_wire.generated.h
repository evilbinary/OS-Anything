/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from fs.ipc; do not edit.
 */

#include "mk.h"

#ifndef OA_FS_IPC_WIRE_GENERATED_H
#define OA_FS_IPC_WIRE_GENERATED_H

static inline void fs_ipc_put_string(mk_msg_t *msg, unsigned int word,
                                     const char *text, unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
    if (max < cap) {
        cap = max;
    }
    unsigned long i = 0;
    if (text) {
        while (text[i] && i + 1 < cap) {
            dst[i] = (unsigned char)text[i];
            i++;
        }
    }
    dst[i] = 0;
}

static inline int fs_ipc_get_string(const mk_msg_t *msg,
                                    unsigned int word, char *out,
                                    unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
    unsigned long i = 0;
    if (!out || max == 0) {
        return -1;
    }
    while (i + 1 < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
    return (int)i;
}

static inline void fs_ipc_put_bytes(mk_msg_t *msg, unsigned int word,
                                    const void *data, unsigned long len,
                                    unsigned long max) {
    unsigned char *dst = (unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
    const unsigned char *src = (const unsigned char *)data;
    if (!src) {
        return;
    }
    if (max < cap) {
        cap = max;
    }
    if (len > cap) {
        len = cap;
    }
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = src[i];
    }
}

static inline unsigned long fs_ipc_get_bytes(const mk_msg_t *msg,
                                             unsigned int word, void *out,
                                             unsigned long len, unsigned long max) {
    const unsigned char *src =
        (const unsigned char *)&msg->words[word];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - word) * sizeof(unsigned long);
    unsigned char *dst = (unsigned char *)out;
    if (!dst) {
        return 0;
    }
    if (max < cap) {
        cap = max;
    }
    if (len > cap) {
        len = cap;
    }
    for (unsigned long i = 0; i < len; i++) {
        dst[i] = src[i];
    }
    return len;
}

static inline void fs_ipc_encode_open(mk_msg_t *msg, int flags, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_OPEN;
    msg->words[0] = (unsigned long)(long)(flags);
    fs_ipc_put_string(msg, 1, path, 72UL);
}

static inline int fs_ipc_decode_open_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 1, out, max);
}

static inline void fs_ipc_encode_read(mk_msg_t *msg, int fd, unsigned long len) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_READ;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(len);
}

static inline void fs_ipc_encode_write(mk_msg_t *msg, int fd, unsigned long len, const void *data) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_WRITE;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(len);
    fs_ipc_put_bytes(msg, 2, data, (unsigned long)(len), 32UL);
}

static inline unsigned long fs_ipc_decode_write_data(const mk_msg_t *msg, void *out, unsigned long max) {
    return fs_ipc_get_bytes(msg, 2, out, (unsigned long)msg->words[1], max);
}

static inline void fs_ipc_encode_lseek(mk_msg_t *msg, int fd, long offset, int whence) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_LSEEK;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(long)(offset);
    msg->words[2] = (unsigned long)(long)(whence);
}

static inline void fs_ipc_encode_close(mk_msg_t *msg, int fd) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_CLOSE;
    msg->words[0] = (unsigned long)(long)(fd);
}

static inline void fs_ipc_encode_stat(mk_msg_t *msg, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_STAT;
    fs_ipc_put_string(msg, 0, path, 80UL);
}

static inline int fs_ipc_decode_stat_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_readdir(mk_msg_t *msg, unsigned long cursor, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_READDIR;
    msg->words[0] = (unsigned long)(cursor);
    fs_ipc_put_string(msg, 1, path, 72UL);
}

static inline int fs_ipc_decode_readdir_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 1, out, max);
}

static inline void fs_ipc_encode_mkdir(mk_msg_t *msg, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_MKDIR;
    fs_ipc_put_string(msg, 0, path, 80UL);
}

static inline int fs_ipc_decode_mkdir_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_unlink(mk_msg_t *msg, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_UNLINK;
    fs_ipc_put_string(msg, 0, path, 80UL);
}

static inline int fs_ipc_decode_unlink_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_rmdir(mk_msg_t *msg, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_RMDIR;
    fs_ipc_put_string(msg, 0, path, 80UL);
}

static inline int fs_ipc_decode_rmdir_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_dup(mk_msg_t *msg, int fd) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_DUP;
    msg->words[0] = (unsigned long)(long)(fd);
}

static inline void fs_ipc_encode_dup2(mk_msg_t *msg, int oldfd, int newfd) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_DUP2;
    msg->words[0] = (unsigned long)(long)(oldfd);
    msg->words[1] = (unsigned long)(long)(newfd);
}

static inline void fs_ipc_encode_clone_proc(mk_msg_t *msg, int parent_pid) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_CLONE_PROC;
    msg->words[0] = (unsigned long)(long)(parent_pid);
}

static inline void fs_ipc_encode_ftruncate(mk_msg_t *msg, int fd, unsigned long len) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_FTRUNCATE;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(len);
}

static inline void fs_ipc_encode_rename_begin(mk_msg_t *msg, const char *oldpath) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_RENAME_BEGIN;
    fs_ipc_put_string(msg, 0, oldpath, 79UL);
}

static inline int fs_ipc_decode_rename_begin_oldpath(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_rename_commit(mk_msg_t *msg, const char *newpath) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_RENAME_COMMIT;
    fs_ipc_put_string(msg, 0, newpath, 79UL);
}

static inline int fs_ipc_decode_rename_commit_newpath(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_symlink_target(mk_msg_t *msg, const char *target) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_SYMLINK_TARGET;
    fs_ipc_put_string(msg, 0, target, 71UL);
}

static inline int fs_ipc_decode_symlink_target_target(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_symlink_create(mk_msg_t *msg, const char *linkpath) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_SYMLINK_CREATE;
    fs_ipc_put_string(msg, 0, linkpath, 79UL);
}

static inline int fs_ipc_decode_symlink_create_linkpath(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_link_old(mk_msg_t *msg, const char *oldpath) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_LINK_OLD;
    fs_ipc_put_string(msg, 0, oldpath, 79UL);
}

static inline int fs_ipc_decode_link_old_oldpath(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_link_new(mk_msg_t *msg, const char *newpath) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_LINK_NEW;
    fs_ipc_put_string(msg, 0, newpath, 79UL);
}

static inline int fs_ipc_decode_link_new_newpath(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_readlink(mk_msg_t *msg, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_READLINK;
    fs_ipc_put_string(msg, 0, path, 79UL);
}

static inline int fs_ipc_decode_readlink_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_lstat(mk_msg_t *msg, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_LSTAT;
    fs_ipc_put_string(msg, 0, path, 79UL);
}

static inline int fs_ipc_decode_lstat_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 0, out, max);
}

static inline void fs_ipc_encode_chmod(mk_msg_t *msg, unsigned int mode, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_CHMOD;
    msg->words[0] = (unsigned long)(mode);
    fs_ipc_put_string(msg, 1, path, 72UL);
}

static inline int fs_ipc_decode_chmod_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 1, out, max);
}

static inline void fs_ipc_encode_fchmod(mk_msg_t *msg, int fd, unsigned int mode) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_FCHMOD;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(mode);
}

static inline void fs_ipc_encode_chown(mk_msg_t *msg, int uid, int gid, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_CHOWN;
    msg->words[0] = (unsigned long)(long)(uid);
    msg->words[1] = (unsigned long)(long)(gid);
    fs_ipc_put_string(msg, 2, path, 64UL);
}

static inline int fs_ipc_decode_chown_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 2, out, max);
}

static inline void fs_ipc_encode_lchown(mk_msg_t *msg, int uid, int gid, const char *path) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_LCHOWN;
    msg->words[0] = (unsigned long)(long)(uid);
    msg->words[1] = (unsigned long)(long)(gid);
    fs_ipc_put_string(msg, 2, path, 64UL);
}

static inline int fs_ipc_decode_lchown_path(const mk_msg_t *msg, char *out, unsigned long max) {
    return fs_ipc_get_string(msg, 2, out, max);
}

static inline void fs_ipc_encode_fchown(mk_msg_t *msg, int fd, int uid, int gid) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_FCHOWN;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(long)(uid);
    msg->words[2] = (unsigned long)(long)(gid);
}

static inline void fs_ipc_encode_fsync(mk_msg_t *msg, int fd) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_FSYNC;
    msg->words[0] = (unsigned long)(long)(fd);
}

static inline void fs_ipc_encode_bulk_attach(mk_msg_t *msg, unsigned long magic, unsigned long version, unsigned int cap) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_BULK_ATTACH;
    msg->words[0] = (unsigned long)(magic);
    msg->words[1] = (unsigned long)(version);
    msg->cap = (unsigned int)(cap);
}

static inline void fs_ipc_encode_bulk_write(mk_msg_t *msg, int fd, unsigned long len) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_BULK_WRITE;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(len);
}

static inline void fs_ipc_encode_bulk_read(mk_msg_t *msg, int fd, unsigned long len) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_BULK_READ;
    msg->words[0] = (unsigned long)(long)(fd);
    msg->words[1] = (unsigned long)(len);
}

static inline void fs_ipc_encode_bulk_info(mk_msg_t *msg) {
    memset(msg, 0, sizeof(*msg));
    msg->label = FS_IPC_OP_BULK_INFO;
}

#endif /* OA_FS_IPC_WIRE_GENERATED_H */
