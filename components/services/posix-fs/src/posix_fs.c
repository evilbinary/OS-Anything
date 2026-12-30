/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 */

#include "posix_fs.h"
#include "posix_core.h"
#include "posix_signal.h"
#include "posix_pipe.h"
#include "process.h"
#include "vfs.h"
#include "serial.h"
#include "usercopy.h"

#define POSIX_FS_IO_CHUNK 256
#define POSIX_FS_SERIAL_CHUNK 128
#define POSIX_FS_PIPE_CHUNK 128

int posix_fs_init(void) {
    vfs_init();
    return 0;
}

void posix_fs_cleanup(int pid) {
    vfs_process_cleanup(pid);
    if (posix_core_pid_valid(pid)) {
        for (int fd = 0; fd < 3; fd++) {
            P_REDIRECT(pid)[fd] = -1;
        }
    }
}


long posix_fs_open(long path, long flags, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_open(process_current(), pathbuf, (int)flags);
}

long posix_fs_read(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len < 0) {
        return -22;
    }
    int pid = process_current();
    unsigned long want = (unsigned long)len;
    if (want == 0) {
        return 0;
    }
    if (posix_core_pid_valid(pid) && fd == 0 && P_REDIRECT(pid)[0] >= 0) {
        fd = P_REDIRECT(pid)[0];
    }
    char kbuf[POSIX_FS_IO_CHUNK];
    if (posix_pipe_is_fd((int)fd)) {
        unsigned long n = want;
        if (n > POSIX_FS_PIPE_CHUNK) {
            n = POSIX_FS_PIPE_CHUNK;
        }
        long read = posix_pipe_read(pid, (int)fd, kbuf, n);
        if (read == -11) {
            return posix_pipe_block_read(pid, (int)fd, buf, n);
        }
        if (read > 0 && copy_to_user((void *)buf, kbuf, (unsigned long)read) != 0) {
            return -14;
        }
        return read;
    }
    if (fd == 0) {
        unsigned long n = want;
        if (n > POSIX_FS_SERIAL_CHUNK) {
            n = POSIX_FS_SERIAL_CHUNK;
        }
        unsigned long i = 0;
        while (i < n) {
            int c = serial_getc();
            if (c < 0) {
                break;
            }
            kbuf[i++] = (char)c;
            if (c == '\n') {
                break;
            }
        }
        if (i == 0) {
            return -11;
        }
        if (copy_to_user((void *)buf, kbuf, i) != 0) {
            return -14;
        }
        return (long)i;
    }
    unsigned long total = 0;
    while (total < want) {
        unsigned long chunk = want - total;
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }
        long read = vfs_read(pid, (int)fd, kbuf, chunk);
        if (read < 0) {
            return total > 0 ? (long)total : read;
        }
        if (read == 0) {
            break;
        }
        if (copy_to_user((void *)(buf + (long)total), kbuf,
                         (unsigned long)read) != 0) {
            return total > 0 ? (long)total : -14;
        }
        total += (unsigned long)read;
        if ((unsigned long)read < chunk) {
            break;
        }
    }
    return (long)total;
}

long posix_fs_close(long fd, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (posix_pipe_is_fd((int)fd)) {
        posix_pipe_close(process_current(), (int)fd);
        return 0;
    }
    return vfs_close(process_current(), (int)fd);
}

long posix_fs_lseek(long fd, long offset, long whence, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (posix_pipe_is_fd((int)fd)) {
        return -29;
    }
    return vfs_seek(process_current(), (int)fd, offset, (int)whence);
}

long posix_fs_unlink(long path, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_unlink(process_current(), pathbuf);
}

long posix_fs_mkdir(long path, long mode, long a2, long a3, long a4, long a5) {
    (void)mode;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_mkdir(process_current(), pathbuf);
}

long posix_fs_stat(long path, long out, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    oa_vfs_stat_t st;
    rc = vfs_stat(process_current(), pathbuf, &st);
    if (rc < 0) {
        return rc;
    }
    if (copy_to_user((void *)out, &st, sizeof(st)) != 0) {
        return -14;
    }
    return 0;
}

long posix_fs_getdents(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (posix_pipe_is_fd((int)fd)) {
        return -22;
    }
    if (len <= 0 || (unsigned long)len < sizeof(oa_vfs_dirent_t)) {
        return -22;
    }
    int pid = process_current();
    unsigned long total = 0;
    while (total + sizeof(oa_vfs_dirent_t) <= (unsigned long)len) {
        oa_vfs_dirent_t de;
        long rc = vfs_readdir(pid, (int)fd, &de);
        if (rc < 0) {
            return total > 0 ? (long)total : rc;
        }
        if (rc == 0) {
            break;
        }
        if (copy_to_user((void *)(buf + (long)total), &de, sizeof(de)) != 0) {
            return total > 0 ? (long)total : -14;
        }
        total += sizeof(de);
    }
    return (long)total;
}

long posix_fs_rmdir(long path, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_rmdir(process_current(), pathbuf);
}

long posix_fs_chdir(long path, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char pathbuf[64];
    int rc = posix_core_copy_path(pathbuf, sizeof(pathbuf), path);
    if (rc < 0) {
        return rc;
    }
    return vfs_chdir(process_current(), pathbuf);
}

long posix_fs_getcwd(long buf, long len, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!buf || len <= 0) {
        return -22;
    }
    char kbuf[256];
    unsigned long n = (unsigned long)len;
    if (n > sizeof(kbuf)) {
        n = sizeof(kbuf);
    }
    int rc = vfs_getcwd(process_current(), kbuf, n);
    if (rc < 0) {
        return rc;
    }
    unsigned long out = 0;
    while (kbuf[out]) {
        out++;
    }
    if (copy_to_user((void *)buf, kbuf, out + 1) != 0) {
        return -14;
    }
    return 0;
}

long posix_fs_write(long fd, long buf, long len, long a3, long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (len < 0) {
        return -22;
    }
    int pid = process_current();
    if ((fd == 1 || fd == 2) && posix_core_pid_valid(pid) && P_REDIRECT(pid)[fd] >= 0) {
        fd = P_REDIRECT(pid)[fd];
    }
    if (!buf) {
        return -22;
    }
    unsigned long want = (unsigned long)len;
    if (want == 0) {
        return 0;
    }
    char kbuf[POSIX_FS_IO_CHUNK];
    if (posix_pipe_is_fd((int)fd)) {
        unsigned long n = want;
        if (n > POSIX_FS_PIPE_CHUNK) {
            n = POSIX_FS_PIPE_CHUNK;
        }
        if (copy_from_user(kbuf, (const void *)buf, n) != 0) {
            return -14;
        }
        long written = posix_pipe_write(pid, (int)fd, kbuf, n);
        if (written == -32) {
            if (posix_core_pid_valid(pid)) {
                (void)posix_signal_send(pid, 13);
            }
            return -32;
        }
        if (written == -11) {
            return posix_pipe_block_write(pid, (int)fd, kbuf, n);
        }
        return written;
    }
    if (fd == 1 || fd == 2) {
        unsigned long total = 0;
        while (total < want) {
            unsigned long chunk = want - total;
            if (chunk > sizeof(kbuf)) {
                chunk = sizeof(kbuf);
            }
            if (copy_from_user(kbuf, (const void *)(buf + (long)total),
                               chunk) != 0) {
                return total > 0 ? (long)total : -14;
            }
            for (unsigned long i = 0; i < chunk; i++) {
                serial_putc(kbuf[i]);
            }
            total += chunk;
        }
        return (long)total;
    }
    unsigned long total = 0;
    while (total < want) {
        unsigned long chunk = want - total;
        if (chunk > sizeof(kbuf)) {
            chunk = sizeof(kbuf);
        }
        if (copy_from_user(kbuf, (const void *)(buf + (long)total),
                           chunk) != 0) {
            return total > 0 ? (long)total : -14;
        }
        long written = vfs_write(pid, (int)fd, kbuf, chunk);
        if (written < 0) {
            return total > 0 ? (long)total : written;
        }
        if (written == 0) {
            break;
        }
        total += (unsigned long)written;
        if ((unsigned long)written < chunk) {
            break;
        }
    }
    return (long)total;
}

long posix_fs_dup(long oldfd, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!posix_core_pid_valid(pid)) {
        return -9;
    }
    int fd = (int)oldfd;
    if (posix_pipe_is_fd(fd)) {
        return posix_pipe_dup(pid, pid, fd);
    }
    if (vfs_fd_valid(pid, fd)) {
        return vfs_dup(pid, pid, fd);
    }
    return -9;
}

long posix_fs_dup2(long oldfd, long newfd, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (!posix_core_pid_valid(pid)) {
        return -9;
    }
    int src = (int)oldfd;
    int dst = (int)newfd;
    int src_is_pipe = posix_pipe_is_fd(src);
    if (src_is_pipe) {
        if (!posix_pipe_is_open(pid, src)) {
            return -9;
        }
    } else if (!vfs_fd_valid(pid, src)) {
        return -9;
    }
    if (src == dst) {
        return dst;
    }
    if (dst >= 0 && dst <= 2) {
        P_REDIRECT(pid)[dst] = src;
        return dst;
    }
    if (src_is_pipe) {
        if (!posix_pipe_is_fd(dst)) {
            return -9;
        }
        return posix_pipe_dup2(pid, src, dst);
    }
    if (dst < OA_VFS_FD_FIRST || dst >= OA_VFS_MAX_FDS) {
        return -9;
    }
    return vfs_dup2(pid, src, dst);
}

long posix_fs_fstat(long fd, long buf, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (buf <= 0) {
        return -22;
    }
    oa_vfs_stat_t st;
    int rc = vfs_fstat(process_current(), (int)fd, &st);
    if (rc < 0) {
        return rc;
    }
    oa_vfs_stat_t out;
    out.type = st.type;
    out.size = st.size;
    if (copy_to_user((void *)buf, &out, sizeof(out)) != 0) {
        return -14;
    }
    return 0;
}