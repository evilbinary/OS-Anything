/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"
#include "fs.h"

#define SHELL_BIN_DEFAULT "/bin"
#define SHELL_EXEC_MAX (256UL * 1024UL)
#define SHELL_LINE_MAX 96

static unsigned char g_exec_buf[SHELL_EXEC_MAX] __attribute__((aligned(16)));
static char g_bin_path[FS_PATH_MAX + 1] = SHELL_BIN_DEFAULT;

static int same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void cmd_error(const char *what, long rc);
static void copy_text(char *dst, const char *src, unsigned long max);
static int has_slash(const char *text);
static const char *base_name(const char *path);

static unsigned long parse_u(const char *s) {
    unsigned long value = 0;
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (unsigned long)(*s - '0');
        s++;
    }
    if (value > 10000) {
        value = 10000;
    }
    return value;
}

static void cmd_help(void) {
    mk_console_puts("[shell] commands: help, echo, ticks, cpu, sleep, ps, "
                    "services, ls, cat, mkdir, write, rm, pwd, cd, bin, exec, "
                    "spawn, exit\n");
}

static int starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

static unsigned long line_text(char *buf, unsigned long pos, const char *text) {
    while (*text && pos + 1 < SHELL_LINE_MAX) {
        buf[pos++] = *text++;
    }
    buf[pos] = 0;
    return pos;
}

static unsigned long line_num(char *buf, unsigned long pos,
                              unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos + 1 < SHELL_LINE_MAX) {
        buf[pos++] = tmp[--n];
    }
    buf[pos] = 0;
    return pos;
}

static void cmd_services(const char *arg) {
    char line[SHELL_LINE_MAX];
    unsigned long n = 0;
    if (starts_with(arg, "stop ")) {
        const char *name = arg + 5;
        long rc = mk_service_stop(name);
        if (rc < 0) {
            cmd_error("stop", rc);
            return;
        }
        n = line_text(line, 0, "[shell] stop ");
        n = line_text(line, n, name);
        line_text(line, n, " ok\n");
        mk_console_puts(line);
        return;
    }
    if (starts_with(arg, "start ")) {
        const char *name = arg + 6;
        long pid = mk_service_start(name);
        if (pid < 0) {
            cmd_error("start", pid);
            return;
        }
        n = line_text(line, 0, "[shell] start ");
        n = line_text(line, n, name);
        n = line_text(line, n, " pid=");
        n = line_num(line, n, (unsigned long)pid);
        line_text(line, n, "\n");
        mk_console_puts(line);
        return;
    }
    if (starts_with(arg, "restart ")) {
        const char *name = arg + 8;
        long pid = mk_service_restart(name);
        if (pid < 0) {
            cmd_error("restart", pid);
            return;
        }
        n = line_text(line, 0, "[shell] restart ");
        n = line_text(line, n, name);
        n = line_text(line, n, " pid=");
        n = line_num(line, n, (unsigned long)pid);
        line_text(line, n, "\n");
        mk_console_puts(line);
        return;
    }
    if (starts_with(arg, "check ")) {
        const char *name = arg + 6;
        int version = 0;
        int ep = 0;
        long rc = mk_service_lookup(name, 1, &ep, &version);
        n = line_text(line, 0, "[shell] ");
        n = line_text(line, n, name);
        if (rc == 0) {
            n = line_text(line, n, " running v");
            n = line_num(line, n, (unsigned long)version);
        } else {
            n = line_text(line, n, " missing");
        }
        line_text(line, n, "\n");
        mk_console_puts(line);
        return;
    }
    mk_console_puts("[shell] services:\n");
    char name[MK_SERVICE_NAME_MAX + 1];
    int version = 0;
    int ep = 0;
    for (int i = 0;; i++) {
        long rc = mk_service_list(i, name, sizeof(name), &version, &ep);
        if (rc <= 0) {
            break;
        }
        n = line_text(line, 0, name);
        n = line_text(line, n, " v");
        n = line_num(line, n, (unsigned long)version);
        line_text(line, n, "\n");
        mk_console_puts(line);
    }
}

static void cmd_error(const char *what, long rc) {
    (void)rc;
    mk_console_puts("[shell] ");
    mk_console_puts(what);
    mk_console_puts(" error\n");
}

static void cmd_cpu(void) {
    mk_console_puts("[shell] cpu: ");
    mk_print_u((unsigned long)mk_getcpu());
    mk_console_puts("\n");
}

static void cmd_spawn(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: spawn <name|path>\n");
        return;
    }
    char path[FS_PATH_MAX + 1];
    if (has_slash(arg)) {
        copy_text(path, arg, sizeof(path));
    } else {
        copy_text(path, g_bin_path, sizeof(path));
        unsigned long len = mk_strlen(path);
        if (len > 0 && path[len - 1] != '/' && len + 1 < sizeof(path)) {
            path[len++] = '/';
            path[len] = 0;
        }
        if (len < sizeof(path)) {
            copy_text(path + len, arg, sizeof(path) - len);
        }
    }

    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        cmd_error("spawn", fd);
        return;
    }
    long total = 0;
    while (total < (long)sizeof(g_exec_buf)) {
        long n = fs_read(fd, g_exec_buf + total,
                         sizeof(g_exec_buf) - (unsigned long)total);
        if (n < 0) {
            fs_close(fd);
            cmd_error("spawn", n);
            return;
        }
        if (n == 0) {
            break;
        }
        total += n;
    }
    fs_close(fd);
    if (total <= 0) {
        mk_console_puts("[shell] spawn: empty file\n");
        return;
    }
    mk_console_puts("[shell] spawn ");
    mk_console_puts(path);
    mk_console_puts(" pid=");
    long pid = mk_exec_image(g_exec_buf, (unsigned long)total,
                             base_name(path));
    if (pid < 0) {
        cmd_error("spawn", pid);
        return;
    }
    mk_print_u((unsigned long)pid);
    mk_console_puts("\n");
}

static void copy_text(char *dst, const char *src, unsigned long max) {
    unsigned long i = 0;
    while (src[i] && i + 1 < max) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int has_slash(const char *text) {
    while (*text) {
        if (*text == '/') {
            return 1;
        }
        text++;
    }
    return 0;
}

static const char *base_name(const char *path) {
    const char *name = path;
    while (*path) {
        if (*path == '/') {
            name = path + 1;
        }
        path++;
    }
    return name;
}

static void cmd_bin(const char *arg) {
    if (*arg) {
        copy_text(g_bin_path, arg, sizeof(g_bin_path));
    }
    mk_console_puts("[shell] bin: ");
    mk_console_puts(g_bin_path);
    mk_console_puts("\n");
}

static void cmd_exec(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: exec <name|path>\n");
        return;
    }

    char path[FS_PATH_MAX + 1];
    if (has_slash(arg)) {
        copy_text(path, arg, sizeof(path));
    } else {
        copy_text(path, g_bin_path, sizeof(path));
        unsigned long len = mk_strlen(path);
        if (len > 0 && path[len - 1] != '/' && len + 1 < sizeof(path)) {
            path[len++] = '/';
            path[len] = 0;
        }
        if (len < sizeof(path)) {
            copy_text(path + len, arg, sizeof(path) - len);
        }
    }

    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        cmd_error("exec", fd);
        return;
    }

    long total = 0;
    while (total < (long)sizeof(g_exec_buf)) {
        long n = fs_read(fd, g_exec_buf + total,
                         sizeof(g_exec_buf) - (unsigned long)total);
        if (n < 0) {
            fs_close(fd);
            cmd_error("exec", n);
            return;
        }
        if (n == 0) {
            break;
        }
        total += n;
    }
    fs_close(fd);

    if (total <= 0) {
        mk_console_puts("[shell] exec: empty file\n");
        return;
    }
    mk_console_puts("[shell] exec ");
    mk_console_puts(path);
    mk_console_puts("\n");
    long pid = mk_exec_image(g_exec_buf, (unsigned long)total,
                             base_name(path));
    if (pid < 0) {
        cmd_error("exec", pid);
    }
}

static void cmd_ticks(void) {
    long ticks = mk_clock_rpc(MK_OP_CLOCK_GET, 0);
    if (ticks < 0) {
        mk_console_puts("[shell] clock error\n");
        return;
    }
    mk_console_puts("[shell] ticks: ");
    mk_print_u((unsigned long)ticks);
    mk_console_puts("\n");
}

static void cmd_ps(void) {
    char buf[1024];
    long n = mk_task_info(buf, sizeof(buf));
    if (n <= 0) {
        mk_console_puts("[shell] ps error\n");
        return;
    }
    mk_console_puts("[shell] ps:\n");
    mk_console_write(buf, (unsigned long)n);
}

static void cmd_ls(const char *arg) {
    const char *path = *arg ? arg : ".";
    mk_console_puts("[shell] ls ");
    mk_console_puts(path);
    mk_console_puts(":\n");

    fs_dirent_t entry;
    unsigned long cursor = 0;
    int count = 0;
    long rc;
    while ((rc = fs_readdir(path, cursor++, &entry)) > 0) {
        mk_console_puts("  ");
        mk_console_puts(entry.name);
        if (entry.type == FS_TYPE_DIR) {
            mk_console_puts("/");
        }
        mk_console_puts("\n");
        count++;
    }
    if (rc < 0) {
        cmd_error("ls", rc);
    } else if (count == 0) {
        mk_console_puts("  (empty)\n");
    }
}

static void cmd_cat(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: cat <path>\n");
        return;
    }
    long fd = fs_open(arg, FS_O_RDONLY);
    if (fd < 0) {
        cmd_error("cat", fd);
        return;
    }
    char buf[64];
    long n;
    while ((n = fs_read(fd, buf, sizeof(buf))) > 0) {
        mk_console_write(buf, (unsigned long)n);
    }
    fs_close(fd);
    if (n < 0) {
        cmd_error("cat", n);
    }
}

static void cmd_mkdir(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: mkdir <path>\n");
        return;
    }
    long rc = fs_mkdir(arg);
    if (rc < 0) {
        cmd_error("mkdir", rc);
        return;
    }
    mk_console_puts("[shell] mkdir ");
    mk_console_puts(arg);
    mk_console_puts("\n");
}

static void cmd_write(const char *arg) {
    char path[FS_NAME_MAX + 1];
    int i = 0;
    while (arg[i] && arg[i] != ' ' && i + 1 < (int)sizeof(path)) {
        path[i] = arg[i];
        i++;
    }
    path[i] = 0;
    while (arg[i] == ' ') {
        i++;
    }
    const char *text = arg + i;
    if (!path[0] || !*text) {
        mk_console_puts("[shell] usage: write <path> <text>\n");
        return;
    }
    long fd = fs_open(path, FS_O_CREAT | FS_O_TRUNC | FS_O_WRONLY);
    if (fd < 0) {
        cmd_error("write", fd);
        return;
    }
    long n = fs_write(fd, text, mk_strlen(text));
    fs_close(fd);
    if (n < 0) {
        cmd_error("write", n);
        return;
    }
    mk_console_puts("[shell] wrote ");
    mk_print_u((unsigned long)n);
    mk_console_puts(" bytes\n");
}

static void cmd_rm(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: rm <path>\n");
        return;
    }
    long rc = fs_unlink(arg);
    if (rc < 0) {
        cmd_error("rm", rc);
        return;
    }
    mk_console_puts("[shell] rm ");
    mk_console_puts(arg);
    mk_console_puts("\n");
}

static void cmd_pwd(void) {
    char buf[FS_PATH_MAX + 1];
    long n = fs_getcwd(buf, sizeof(buf));
    if (n < 0) {
        cmd_error("pwd", n);
        return;
    }
    mk_console_puts("[shell] cwd: ");
    mk_console_puts(buf);
    mk_console_puts("\n");
}

static void cmd_cd(const char *arg) {
    if (!*arg) {
        mk_console_puts("[shell] usage: cd <path>\n");
        return;
    }
    long rc = fs_chdir(arg);
    if (rc < 0) {
        cmd_error("cd", rc);
        return;
    }
    cmd_pwd();
}

static void cmd_sleep(const char *arg) {
    unsigned long ms = parse_u(arg);
    mk_console_puts("[shell] sleep ");
    mk_print_u(ms);
    mk_console_puts(" ms\n");
    mk_clock_rpc(MK_OP_CLOCK_SLEEP, ms);
    mk_console_puts("[shell] sleep ok\n");
}

static void bootstrap_services(void) {
    oa_iface_t iface;
    (void)oa_service_open("console.v1", 1, 0, &iface);
    (void)oa_service_open("clock.v1", 1, 0, &iface);
    (void)oa_service_open("fs.v1", 1, 0, &iface);
}

int main(void) {
    mk_msg_t start;
    if (mk_ipc_recv(MK_EP_SHELL, &start) < 0) {
        mk_exit(1);
    }
    mk_ipc_reply(&start);
    bootstrap_services();
    mk_console_puts("[shell] services online\n");
    mk_clock_rpc(MK_OP_CLOCK_SLEEP, 50);

    mk_console_puts("[shell] microkernel shell\n");
    cmd_help();
    mk_console_puts("[shell] echo: microkernel shell\n");
    cmd_ticks();
    cmd_ps();
    mk_console_puts("[shell] ready\n");

    for (;;) {
        mk_console_puts("oa> ");
        char line[40];
        long n = mk_console_readline(line, sizeof(line) - 1);
        if (n < 0) {
            break;
        }
        line[n] = 0;

        char *p = line;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        char *cmd = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = 0;
            while (*p == ' ' || *p == '\t') {
                p++;
            }
        }
        char *arg = p;
        if (!*cmd) {
            continue;
        }

        if (same(cmd, "help")) {
            cmd_help();
        } else if (same(cmd, "echo")) {
            mk_console_puts("[shell] echo: ");
            mk_console_puts(arg);
            mk_console_puts("\n");
        } else if (same(cmd, "ticks")) {
            cmd_ticks();
        } else if (same(cmd, "cpu")) {
            cmd_cpu();
        } else if (same(cmd, "sleep")) {
            cmd_sleep(arg);
        } else if (same(cmd, "ps")) {
            cmd_ps();
        } else if (same(cmd, "services")) {
            cmd_services(arg);
        } else if (same(cmd, "ls")) {
            cmd_ls(arg);
        } else if (same(cmd, "cat")) {
            cmd_cat(arg);
        } else if (same(cmd, "mkdir")) {
            cmd_mkdir(arg);
        } else if (same(cmd, "write")) {
            cmd_write(arg);
        } else if (same(cmd, "rm")) {
            cmd_rm(arg);
        } else if (same(cmd, "pwd")) {
            cmd_pwd();
        } else if (same(cmd, "cd")) {
            cmd_cd(arg);
        } else if (same(cmd, "bin")) {
            cmd_bin(arg);
        } else if (same(cmd, "exec")) {
            cmd_exec(arg);
        } else if (same(cmd, "spawn")) {
            cmd_spawn(arg);
        } else if (same(cmd, "exit")) {
            mk_console_puts("[shell] bye\n");
            mk_exit(0);
        } else {
            cmd_exec(cmd);
        }
    }
    mk_exit(0);
    return 0;
}
