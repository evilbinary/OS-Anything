/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * ext2 metadata + DAC test.  The root phase inspects an existing disk inode
 * (mode/uid/gid), exercises chmod/chown on disk nodes, prepares a private
 * home for uid=1001, then asks the kernel to spawn this same image as
 * uid=1001.  The non-root phase checks disk DAC and creates owned inodes.
 */

#include "mk.h"
#include "fs.h"

static int g_failures;

static void line_ok(const char *name, int ok) {
    mk_console_puts("[ext2-meta] ");
    mk_console_puts(name);
    mk_console_puts(ok ? " ok=1\n" : " ok=0\n");
    if (!ok) {
        g_failures++;
    }
}

static int write_file(const char *path, const char *text) {
    long fd = fs_open(path, FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
    if (fd < 0) {
        return 0;
    }
    unsigned long len = 0;
    while (text[len]) {
        len++;
    }
    long n = fs_write((int)fd, text, len);
    (void)fs_close((int)fd);
    return n == (long)len;
}

static int file_is(const char *path, const char *expect) {
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    char buf[32];
    long n = fs_read((int)fd, buf, sizeof(buf) - 1);
    (void)fs_close((int)fd);
    if (n < 0) {
        return 0;
    }
    buf[n] = 0;
    int eq = 1;
    int i = 0;
    while (expect[i] || buf[i]) {
        if (buf[i] != expect[i]) {
            eq = 0;
            break;
        }
        i++;
    }
    return eq;
}

static int pid_alive(long pid) {
    char buf[2048];
    long n = mk_task_info(buf, sizeof(buf));
    if (n <= 0) {
        return 0;
    }
    for (long i = 0; i < n;) {
        long start = i;
        while (i < n && buf[i] != '\n') {
            i++;
        }
        if (buf[start] < '0' || buf[start] > '9') {
            if (i < n) {
                i++;
            }
            continue;
        }
        long value = 0;
        long p = start;
        while (p < i && buf[p] >= '0' && buf[p] <= '9') {
            value = value * 10 + (buf[p] - '0');
            p++;
        }
        if (value == pid) {
            return 1;
        }
        if (i < n) {
            i++;
        }
    }
    return 0;
}

static int root_phase(void) {
    fs_stat_t st;
    int stat_ok = fs_stat("/ext2/hello.txt", &st) == 0 &&
                  st.type == FS_TYPE_FILE && st.uid == 0 &&
                  st.gid == 0 && (st.mode & 0777U) == 0644U;
    line_ok("stat", stat_ok);

    /* Make repeated QEMU runs idempotent when the ext2 disk image is reused. */
    (void)fs_unlink("/ext2/uhome/user.txt");
    (void)fs_rmdir("/ext2/uhome/sub");
    (void)fs_rmdir("/ext2/uhome");
    (void)fs_unlink("/ext2/meta-test.txt");
    (void)fs_unlink("/ext2/rootfile.txt");

    int meta_ok = write_file("/ext2/meta-test.txt", "meta") &&
                  fs_stat("/ext2/meta-test.txt", &st) == 0 &&
                  st.uid == 0 && st.gid == 0 &&
                  (st.mode & 0777U) == 0644U &&
                  fs_chmod("/ext2/meta-test.txt", 0600) == 0 &&
                  fs_chown("/ext2/meta-test.txt", 1002, 1002) == 0 &&
                  fs_stat("/ext2/meta-test.txt", &st) == 0 &&
                  st.uid == 1002 && st.gid == 1002 &&
                  (st.mode & 0777U) == 0600U;
    int root_file = write_file("/ext2/rootfile.txt", "root") &&
                    fs_stat("/ext2/rootfile.txt", &st) == 0 &&
                    st.uid == 0 && (st.mode & 0777U) == 0644U;
    int home_ok = fs_mkdir("/ext2/uhome") == 0 &&
                  fs_chown("/ext2/uhome", 1001, 1001) == 0 &&
                  fs_chmod("/ext2/uhome", 0700) == 0 &&
                  fs_stat("/ext2/uhome", &st) == 0 &&
                  st.uid == 1001 && st.gid == 1001 &&
                  (st.mode & 0777U) == 0700U;
    line_ok("root", meta_ok && root_file && home_ok);

    long pid = mk_spawn_user("ext2-meta-test", 1001);
    int child_ok = 0;
    if (pid > 0) {
        for (int i = 0; i < 500; i++) {
            int files_ok = fs_stat("/ext2/uhome/user.txt", &st) == 0 &&
                           st.uid == 1001 && st.gid == 0 &&
                           (st.mode & 0777U) == 0600U &&
                           fs_stat("/ext2/uhome/sub", &st) == 0 &&
                           st.type == FS_TYPE_DIR && st.uid == 1001 &&
                           (st.mode & 0777U) == 0755U &&
                           file_is("/ext2/uhome/user.txt", "user");
            if (files_ok) {
                child_ok = 1;
            }
            if (!pid_alive(pid)) {
                break;
            }
            mk_sleep_ticks(1);
        }
    }
    line_ok("child-owner", child_ok);
    mk_console_puts("[ext2-meta] done\n");
    return g_failures == 0;
}

static int user_phase(void) {
    long uid = mk_getuid();
    fs_stat_t st;
    int read_ok = file_is("/ext2/hello.txt", "hello from ext2\n");
    int secret_deny = fs_open("/ext2/meta-test.txt", FS_O_RDONLY) < 0;
    int write_deny = fs_open("/ext2/rootfile.txt", FS_O_WRONLY) < 0;
    int chown_deny = fs_chown("/ext2/rootfile.txt", 1001, 1001) < 0;
    int create_ok = write_file("/ext2/uhome/user.txt", "user") &&
                    fs_stat("/ext2/uhome/user.txt", &st) == 0 &&
                    st.uid == 1001 && st.gid == 0 &&
                    (st.mode & 0777U) == 0644U &&
                    fs_mkdir("/ext2/uhome/sub") == 0 &&
                    fs_stat("/ext2/uhome/sub", &st) == 0 &&
                    st.uid == 1001 && (st.mode & 0777U) == 0755U;
    int chmod_ok = fs_chmod("/ext2/uhome/user.txt", 0600) == 0 &&
                   fs_stat("/ext2/uhome/user.txt", &st) == 0 &&
                   (st.mode & 0777U) == 0600U;
    int ok = uid == 1001 && read_ok && secret_deny && write_deny &&
             chown_deny && create_ok && chmod_ok;

    mk_console_puts("[ext2-meta-probe] ");
    mk_console_puts(uid == 1001 ? "uid=1001 " : "uid=fail ");
    mk_console_puts(read_ok ? "read=1 " : "read=0 ");
    mk_console_puts(secret_deny ? "secret_deny=1 " : "secret_deny=0 ");
    mk_console_puts(write_deny ? "write_deny=1 " : "write_deny=0 ");
    mk_console_puts(chown_deny ? "chown_deny=1 " : "chown_deny=0 ");
    mk_console_puts(create_ok ? "create=1 " : "create=0 ");
    mk_console_puts(chmod_ok ? "chmod=1 " : "chmod=0 ");
    mk_console_puts(ok ? "ok=1\n" : "ok=0\n");
    return ok;
}

int main(void) {
    if (mk_getuid() != 0) {
        int ok = user_phase();
        mk_exit(ok ? 0 : 1);
        return 0;
    }
    int ok = root_phase();
    mk_exit(ok ? 0 : 1);
    return 0;
}
