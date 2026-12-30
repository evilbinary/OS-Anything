/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "mk.h"
#include "fs.h"
#include "fs_bulk.h"
#include "libuser.h"

#define SHELL_BIN_DEFAULT "/bin"
#define SHELL_EXEC_MAX (48UL * 1024UL * 1024UL)
#define SHELL_PAGE_SIZE 4096UL
#define SHELL_LINE_MAX 96

typedef struct {
    unsigned char *buf;
    unsigned long map_size;
    long total;
} shell_image_t;

static char g_bin_path[FS_PATH_MAX + 1] = SHELL_BIN_DEFAULT;

static int shell_read_image(const char *path, shell_image_t *img) {
    img->buf = 0;
    img->map_size = 0;
    img->total = 0;
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        return (int)fd;
    }
    fs_stat_t st;
    long rc = fs_stat(path, &st);
    if (rc < 0) {
        fs_close((int)fd);
        return (int)rc;
    }
    if (st.type != FS_TYPE_FILE) {
        fs_close((int)fd);
        return -22;
    }
    if (st.size == 0) {
        fs_close((int)fd);
        return 0;
    }
    if (st.size > SHELL_EXEC_MAX) {
        fs_close((int)fd);
        return -12;
    }
    unsigned long map_size =
        (st.size + SHELL_PAGE_SIZE - 1UL) & ~(SHELL_PAGE_SIZE - 1UL);
    long va = mk_mmap(0, (long)map_size, OA_PROT_READ | OA_PROT_WRITE,
                      0, -1, 0);
    if (va <= 0) {
        fs_close((int)fd);
        return va < 0 ? (int)va : -12;
    }
    long total = fs_bulk_read((int)fd, (void *)va, st.size);
    fs_close((int)fd);
    if (total <= 0) {
        (void)mk_munmap(va, (long)map_size);
        return total < 0 ? (int)total : -22;
    }
    img->buf = (unsigned char *)(unsigned long)va;
    img->map_size = map_size;
    img->total = total;
    return 0;
}

static void shell_free_image(shell_image_t *img) {
    if (img->buf) {
        (void)mk_munmap((long)(unsigned long)img->buf,
                        (long)img->map_size);
        img->buf = 0;
        img->map_size = 0;
        img->total = 0;
    }
}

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

static void cmd_services(const char *arg) {
    char line[SHELL_LINE_MAX];
    if (starts_with(arg, "stop ")) {
        const char *name = arg + 5;
        long rc = mk_service_stop(name);
        if (rc < 0) {
            cmd_error("stop", rc);
            return;
        }
        oa_snprintf(line, sizeof(line), "[shell] stop %s ok\n", name);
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
        oa_snprintf(line, sizeof(line), "[shell] start %s pid=%lu\n", name,
                    (unsigned long)pid);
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
        oa_snprintf(line, sizeof(line), "[shell] restart %s pid=%lu\n", name,
                    (unsigned long)pid);
        mk_console_puts(line);
        return;
    }
    if (starts_with(arg, "check ")) {
        const char *name = arg + 6;
        int version = 0;
        int ep = 0;
        long rc = mk_service_lookup(name, 1, &ep, &version);
        if (rc == 0) {
            oa_snprintf(line, sizeof(line), "[shell] %s running v%d\n", name,
                        version);
        } else {
            oa_snprintf(line, sizeof(line), "[shell] %s missing\n", name);
        }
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
        oa_snprintf(line, sizeof(line), "%s v%d\n", name, version);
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

    shell_image_t image;
    long rc = shell_read_image(path, &image);
    if (rc < 0) {
        cmd_error("spawn", rc);
        return;
    }
    if (image.total == 0) {
        mk_console_puts("[shell] spawn: empty file\n");
        return;
    }
    mk_console_puts("[shell] spawn ");
    mk_console_puts(path);
    mk_console_puts(" pid=");
    long pid = mk_exec_image(image.buf, (unsigned long)image.total,
                             base_name(path));
    shell_free_image(&image);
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

    shell_image_t image;
    long rc = shell_read_image(path, &image);
    if (rc < 0) {
        cmd_error("exec", rc);
        return;
    }

    if (image.total == 0) {
        mk_console_puts("[shell] exec: empty file\n");
        return;
    }
    mk_console_puts("[shell] exec ");
    mk_console_puts(path);
    mk_console_puts("\n");
    long pid = mk_exec_image(image.buf, (unsigned long)image.total,
                             base_name(path));
    shell_free_image(&image);
    if (pid < 0) {
        cmd_error("exec", pid);
    }
}

static void cmd_ticks(void) {
    long ticks = mk_monotonic_ms();
    if (ticks < 0) {
        mk_console_puts("[shell] clock error\n");
        return;
    }
    mk_console_puts("[shell] ticks: ");
    mk_print_u((unsigned long)ticks);
    mk_console_puts("\n");
}

static void cmd_ps(void) {
    char buf[2048];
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
    mk_sleep(ms);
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
    mk_sleep(50);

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
