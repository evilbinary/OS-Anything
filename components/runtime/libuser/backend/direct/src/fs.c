/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * fs.v1 direct binding: calls the VFS implementation linked into the kernel
 * image instead of sending IPC.  The single unikernel owner is VFS_DIRECT_OWNER.
 */

#include "fs.h"
#include "vfs.h"
#include "direct_vfs.h"

static int fs_ensure(void) {
    return direct_vfs_ensure() == 0 ? 0 : FS_EINVAL;
}

long fs_open(const char *path, int flags) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_open((int)VFS_DIRECT_OWNER, path, flags);
}

long fs_read(int fd, void *buf, unsigned long len) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_read((int)VFS_DIRECT_OWNER, fd, buf, len);
}

long fs_write(int fd, const void *buf, unsigned long len) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_write((int)VFS_DIRECT_OWNER, fd, buf, len);
}

long fs_write_raw(int fd, const void *buf, unsigned long len) {
    return fs_write(fd, buf, len);
}

long fs_lseek(int fd, long offset, int whence) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_seek((int)VFS_DIRECT_OWNER, fd, offset, whence);
}

long fs_close(int fd) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_close((int)VFS_DIRECT_OWNER, fd);
}

extern int vfs_lstat(int pid, const char *path, oa_vfs_stat_t *out)
    __attribute__((weak));
long fs_stat(const char *path, fs_stat_t *out) {
    if (!out || fs_ensure() != 0) {
        return FS_EINVAL;
    }
    oa_vfs_stat_t st;
    long rc = vfs_stat((int)VFS_DIRECT_OWNER, path, &st);
    if (rc < 0) {
        return rc;
    }
    out->type = st.type;
    out->size = st.size;
    out->mode = st.mode;
    out->uid = st.uid;
    out->gid = st.gid;
    return 0;
}

long fs_lstat(const char *path, fs_stat_t *out) {
    if (!out || fs_ensure() != 0) {
        return FS_EINVAL;
    }
    oa_vfs_stat_t st;
    long rc = vfs_lstat((int)VFS_DIRECT_OWNER, path, &st);
    if (rc < 0) {
        return rc;
    }
    out->type = st.type;
    out->size = st.size;
    out->mode = st.mode;
    out->uid = st.uid;
    out->gid = st.gid;
    return 0;
}

long fs_readdir(const char *path, unsigned long cursor, fs_dirent_t *out) {
    if (!out || fs_ensure() != 0) {
        return FS_EINVAL;
    }
    int fd = vfs_open((int)VFS_DIRECT_OWNER, path, OA_VFS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    oa_vfs_dirent_t entry;
    long rc = 0;
    for (unsigned long i = 0; i <= cursor; i++) {
        rc = vfs_readdir((int)VFS_DIRECT_OWNER, fd, &entry);
        if (rc <= 0) {
            break;
        }
    }
    vfs_close((int)VFS_DIRECT_OWNER, fd);
    if (rc <= 0) {
        return rc < 0 ? rc : 0;
    }
    out->type = entry.type;
    unsigned long n = 0;
    while (entry.name[n] && n < FS_NAME_MAX) {
        out->name[n] = entry.name[n];
        n++;
    }
    out->name[n] = 0;
    return 1;
}

long fs_mkdir(const char *path) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_mkdir((int)VFS_DIRECT_OWNER, path);
}

long fs_unlink(const char *path) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_unlink((int)VFS_DIRECT_OWNER, path);
}

long fs_chdir(const char *path) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_chdir((int)VFS_DIRECT_OWNER, path);
}

long fs_getcwd(char *buf, unsigned long len) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_getcwd((int)VFS_DIRECT_OWNER, buf, len);
}

long fs_chmod(const char *path, unsigned int mode) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_chmod((int)VFS_DIRECT_OWNER, path, mode);
}

long fs_fchmod(int fd, unsigned int mode) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_fchmod((int)VFS_DIRECT_OWNER, fd, mode);
}

long fs_chown(const char *path, int uid, int gid) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_chown((int)VFS_DIRECT_OWNER, path, uid, gid);
}

long fs_lchown(const char *path, int uid, int gid) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_lchown((int)VFS_DIRECT_OWNER, path, uid, gid);
}

long fs_fchown(int fd, int uid, int gid) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_fchown((int)VFS_DIRECT_OWNER, fd, uid, gid);
}

long fs_fsync(int fd) {
    if (fs_ensure() != 0) {
        return FS_EINVAL;
    }
    return vfs_fsync((int)VFS_DIRECT_OWNER, fd);
}
