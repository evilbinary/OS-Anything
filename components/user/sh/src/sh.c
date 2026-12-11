/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#include "userlib.h"

static char *g_envp[] = {"PATH=/ext2", "HOME=/", 0};

static void list_dir(const char *path) {
    int fd = (int)oa_syscall3(OA_SYS_OPEN, (long)path, OA_O_RDONLY, 0);
    if (fd < 0) {
        oa_puts("ls: cannot open ");
        oa_puts(path);
        oa_puts("\n");
        return;
    }
    oa_dirent_t entries[8];
    for (;;) {
        long n = oa_syscall3(OA_SYS_GETDENTS, fd, (long)entries, (long)sizeof(entries));
        if (n < 0) {
            oa_puts("ls: read error ");
            oa_put_num(n);
            oa_puts("\n");
            break;
        }
        if (n == 0) {
            break;
        }
        long count = n / (long)sizeof(oa_dirent_t);
        for (long i = 0; i < count; i++) {
            if (entries[i].type == 2) {
                oa_write(1, "d ", 2);
            } else {
                oa_write(1, "- ", 2);
            }
            oa_puts(entries[i].name);
            oa_write(1, "\n", 1);
        }
    }
    oa_syscall(OA_SYS_CLOSE, fd);
}

static void cat_file(const char *path) {
    int fd = (int)oa_syscall3(OA_SYS_OPEN, (long)path, OA_O_RDONLY, 0);
    if (fd < 0) {
        oa_puts("cat: cannot open ");
        oa_puts(path);
        oa_puts("\n");
        return;
    }
    char buf[128];
    for (;;) {
        long n = oa_syscall3(OA_SYS_READ, fd, (long)buf, sizeof(buf));
        if (n < 0) {
            oa_puts("cat: read error\n");
            break;
        }
        if (n == 0) {
            break;
        }
        oa_write(1, buf, (unsigned long)n);
    }
    oa_syscall(OA_SYS_CLOSE, fd);
}

static void show_stat(const char *path) {
    oa_stat_t st;
    long rc = oa_syscall3(OA_SYS_STAT, (long)path, (long)&st, 0);
    if (rc < 0) {
        oa_puts("stat: cannot stat ");
        oa_puts(path);
        oa_puts("\n");
        return;
    }
    oa_puts("type ");
    oa_put_num(st.type);
    oa_puts(" size ");
    oa_put_num((long)st.size);
    oa_puts("\n");
}

static int run_external(char **argv) {
    if (!argv || !argv[0]) {
        return 0;
    }
    char path[64];
    oa_make_path(path, sizeof(path), argv[0]);
    long pid = oa_syscall3(OA_SYS_SPAWN, (long)path, (long)argv, (long)g_envp);
    if (pid < 0) {
        oa_puts("sh: not found: ");
        oa_puts(argv[0]);
        oa_puts("\n");
        return 0;
    }
    long code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("[sh] exit ");
    oa_put_num(code);
    oa_puts("\n");
    return 1;
}

static void execute_line(char *line);

static void run_boot_script_real(void) {
    int fd = (int)oa_syscall3(OA_SYS_OPEN, (long)"/ext2/boot.sh", OA_O_RDONLY, 0);
    if (fd < 0) {
        return;
    }
    oa_puts("[sh] boot script\n");
    char line[160];
    int len = 0;
    for (;;) {
        char c = 0;
        long n = oa_syscall3(OA_SYS_READ, fd, (long)&c, 1);
        if (n <= 0) {
            break;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            line[len] = 0;
            if (len > 0) {
                execute_line(line);
            }
            len = 0;
            continue;
        }
        if (len < (int)sizeof(line) - 1) {
            line[len++] = c;
        }
    }
    if (len > 0) {
        line[len] = 0;
        execute_line(line);
    }
    oa_syscall(OA_SYS_CLOSE, fd);
}

static int file_exists(const char *path) {
    int fd = (int)oa_syscall3(OA_SYS_OPEN, (long)path, OA_O_RDONLY, 0);
    if (fd < 0) {
        return 0;
    }
    oa_syscall(OA_SYS_CLOSE, fd);
    return 1;
}

static void execute_line(char *line) {
    char *argv[8];
    int argc = oa_split_line(line, argv, 8);
    if (argc == 0) {
        return;
    }

    const char *redirect = 0;
    for (int i = 1; i < argc; i++) {
        if (oa_str_eq(argv[i], ">")) {
            if (i + 1 < argc) {
                redirect = argv[i + 1];
            }
            argc = i;
            break;
        }
    }

    if (oa_str_eq(argv[0], "help")) {
        oa_puts("builtins: help echo pwd cd ls cat stat mkdir rm rmdir touch run exec pid exit\n");
        oa_puts("external: commands resolve to /ext2/<name>\n");
        return;
    }
    if (oa_str_eq(argv[0], "echo")) {
        int fd = 1;
        if (redirect) {
            fd = (int)oa_syscall3(OA_SYS_OPEN, (long)redirect, OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0);
            if (fd < 0) {
                oa_puts("sh: cannot write ");
                oa_puts(redirect);
                oa_puts("\n");
                return;
            }
        }
        for (int i = 1; i < argc; i++) {
            if (i > 1) {
                oa_write(fd, " ", 1);
            }
            oa_write(fd, argv[i], oa_strlen(argv[i]));
        }
        oa_write(fd, "\n", 1);
        if (fd != 1) {
            oa_syscall(OA_SYS_CLOSE, fd);
        }
        return;
    }
    if (oa_str_eq(argv[0], "pwd")) {
        char cwd[64];
        long rc = oa_syscall3(OA_SYS_GETCWD, (long)cwd, sizeof(cwd), 0);
        if (rc < 0) {
            oa_puts("pwd: error\n");
        } else {
            oa_puts(cwd);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "cd")) {
        const char *path = argc > 1 ? argv[1] : "/";
        long rc = oa_syscall(OA_SYS_CHDIR, (long)path);
        if (rc < 0) {
            oa_puts("cd: cannot enter ");
            oa_puts(path);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "ls")) {
        list_dir(argc > 1 ? argv[1] : ".");
        return;
    }
    if (oa_str_eq(argv[0], "cat")) {
        if (argc < 2) {
            oa_puts("cat: missing path\n");
            return;
        }
        cat_file(argv[1]);
        return;
    }
    if (oa_str_eq(argv[0], "stat")) {
        if (argc < 2) {
            oa_puts("stat: missing path\n");
            return;
        }
        show_stat(argv[1]);
        return;
    }
    if (oa_str_eq(argv[0], "mkdir")) {
        if (argc < 2) {
            oa_puts("mkdir: missing path\n");
            return;
        }
        long rc = oa_syscall(OA_SYS_MKDIR, (long)argv[1]);
        if (rc < 0) {
            oa_puts("mkdir: error ");
            oa_put_num(rc);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "rm")) {
        if (argc < 2) {
            oa_puts("rm: missing path\n");
            return;
        }
        long rc = oa_syscall(OA_SYS_UNLINK, (long)argv[1]);
        if (rc < 0) {
            oa_puts("rm: error ");
            oa_put_num(rc);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "rmdir")) {
        if (argc < 2) {
            oa_puts("rmdir: missing path\n");
            return;
        }
        long rc = oa_syscall(OA_SYS_RMDIR, (long)argv[1]);
        if (rc < 0) {
            oa_puts("rmdir: error ");
            oa_put_num(rc);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "touch")) {
        if (argc < 2) {
            oa_puts("touch: missing path\n");
            return;
        }
        int fd = (int)oa_syscall3(OA_SYS_OPEN, (long)argv[1], OA_O_WRONLY | OA_O_CREAT, 0);
        if (fd < 0) {
            oa_puts("touch: error ");
            oa_put_num(fd);
            oa_puts("\n");
        } else {
            oa_syscall(OA_SYS_CLOSE, fd);
        }
        return;
    }
    if (oa_str_eq(argv[0], "run")) {
        if (argc < 2) {
            oa_puts("run: missing path\n");
            return;
        }
        (void)run_external(&argv[1]);
        return;
    }
    if (oa_str_eq(argv[0], "exec")) {
        if (argc < 2) {
            oa_puts("exec: missing path\n");
            return;
        }
        long rc = oa_syscall3(OA_SYS_EXECVE, (long)argv[1], (long)&argv[1], (long)g_envp);
        if (rc < 0) {
            oa_puts("exec: error ");
            oa_put_num(rc);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "pid")) {
        oa_put_num(oa_syscall(OA_SYS_GETPID, 0));
        oa_puts("\n");
        return;
    }
    if (oa_str_eq(argv[0], "exit")) {
        oa_syscall(OA_SYS_EXIT, 0);
        for (;;) {
        }
    }

    (void)run_external(argv);
}

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    oa_puts("[sh] OS-Anything shell\n");
    if (!file_exists("/ext2/interactive")) {
        run_boot_script_real();
    }
    oa_puts("[sh] ready\n");
    char line[160];
    for (;;) {
        oa_puts("oa> ");
        int n = oa_read_line(line, sizeof(line));
        if (n >= 0) {
            execute_line(line);
        }
    }
}
