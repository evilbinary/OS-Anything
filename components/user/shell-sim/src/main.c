/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host-native shell simulator.  Standard C only: the same source builds and
 * runs on Windows, Linux and macOS.  It keeps a small in-memory filesystem
 * seeded with /etc/motd and /ext2/boot.sh, and exposes a minimal shell loop.
 * Interactive mode is used when no --workload is passed.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FS_MAX_NODES 64
#define FS_PATH_MAX 96
#define FS_DATA_MAX 512
#define SH_LINE_MAX 512

typedef struct {
    int used;
    int is_dir;
    char path[FS_PATH_MAX];
    char data[FS_DATA_MAX];
} fs_node_t;

static fs_node_t g_nodes[FS_MAX_NODES];
static char g_cwd[FS_PATH_MAX] = "/";
static int g_running = 1;

static void out(const char *text) {
    fputs(text, stdout);
}

static int is_space_char(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static void trim_line(char *line) {
    size_t n = strlen(line);
    while (n > 0 && is_space_char(line[n - 1])) {
        line[--n] = 0;
    }
    size_t start = 0;
    while (line[start] && is_space_char(line[start])) {
        start++;
    }
    if (start > 0) {
        memmove(line, line + start, strlen(line + start) + 1);
    }
}

static int normalize_path(const char *base, const char *path, char *out_path,
                          size_t cap) {
    if (!path || !path[0]) {
        snprintf(out_path, cap, "%s", base && base[0] ? base : "/");
        return 0;
    }
    char input[FS_PATH_MAX];
    if (path[0] == '/') {
        snprintf(input, sizeof(input), "%s", path);
    } else {
        if (base && strcmp(base, "/") != 0) {
            snprintf(input, sizeof(input), "%s/%s", base, path);
        } else {
            snprintf(input, sizeof(input), "/%s", path);
        }
    }
    char temp[FS_PATH_MAX];
    snprintf(temp, sizeof(temp), "%s", input);
    char *parts[32];
    int count = 0;
    char *tok = strtok(temp, "/");
    while (tok) {
        if (strcmp(tok, ".") == 0) {
            /* skip */
        } else if (strcmp(tok, "..") == 0) {
            if (count > 0) {
                count--;
            }
        } else if (count < 32) {
            parts[count++] = tok;
        }
        tok = strtok(0, "/");
    }
    if (count == 0) {
        snprintf(out_path, cap, "/");
        return 0;
    }
    size_t pos = 0;
    if (cap == 0) {
        return -1;
    }
    out_path[0] = 0;
    for (int i = 0; i < count; i++) {
        int n = snprintf(out_path + pos, cap - pos, "/%s", parts[i]);
        if (n < 0 || (size_t)n >= cap - pos) {
            return -1;
        }
        pos += (size_t)n;
    }
    return 0;
}

static fs_node_t *fs_find(const char *path) {
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (g_nodes[i].used && strcmp(g_nodes[i].path, path) == 0) {
            return &g_nodes[i];
        }
    }
    return 0;
}

static fs_node_t *fs_add(const char *path, int is_dir) {
    if (fs_find(path)) {
        return 0;
    }
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!g_nodes[i].used) {
            memset(&g_nodes[i], 0, sizeof(g_nodes[i]));
            g_nodes[i].used = 1;
            g_nodes[i].is_dir = is_dir;
            snprintf(g_nodes[i].path, sizeof(g_nodes[i].path), "%s", path);
            return &g_nodes[i];
        }
    }
    return 0;
}

static int parent_dir_exists(const char *path) {
    char parent[FS_PATH_MAX];
    snprintf(parent, sizeof(parent), "%s", path);
    char *slash = strrchr(parent, '/');
    if (!slash) {
        return 0;
    }
    if (slash == parent) {
        parent[1] = 0;
    } else {
        *slash = 0;
    }
    fs_node_t *node = fs_find(parent);
    return node && node->is_dir;
}

static int fs_mkdir_path(const char *path) {
    if (strcmp(path, "/") == 0) {
        return 0;
    }
    if (!parent_dir_exists(path)) {
        return -2;
    }
    if (fs_find(path)) {
        return -17;
    }
    return fs_add(path, 1) ? 0 : -28;
}

static int fs_write_file(const char *path, const char *data) {
    if (!parent_dir_exists(path)) {
        return -2;
    }
    fs_node_t *node = fs_find(path);
    if (node) {
        if (node->is_dir) {
            return -21;
        }
        snprintf(node->data, sizeof(node->data), "%s", data);
        return 0;
    }
    node = fs_add(path, 0);
    if (!node) {
        return -28;
    }
    snprintf(node->data, sizeof(node->data), "%s", data);
    return 0;
}

static void fs_seed(void) {
    memset(g_nodes, 0, sizeof(g_nodes));
    fs_add("/", 1);
    fs_add("/etc", 1);
    fs_add("/ext2", 1);
    fs_add("/tmp", 1);
    fs_add("/users", 1);
    fs_add("/users/guest", 1);
    fs_write_file("/etc/motd", "OS-Anything shell-sim\n");
    fs_write_file("/etc/hostname", "shell-sim\n");
    fs_write_file("/ext2/boot.sh", "echo hello from shell-sim\n");
    snprintf(g_cwd, sizeof(g_cwd), "/");
}

static int fs_remove_path(const char *path) {
    if (strcmp(path, "/") == 0) {
        return -1;
    }
    fs_node_t *node = fs_find(path);
    if (!node) {
        return -2;
    }
    if (node->is_dir) {
        size_t plen = strlen(path);
        for (int i = 0; i < FS_MAX_NODES; i++) {
            if (!g_nodes[i].used || strcmp(g_nodes[i].path, path) == 0) {
                continue;
            }
            if (strncmp(g_nodes[i].path, path, plen) == 0 &&
                g_nodes[i].path[plen] == '/') {
                return -39;
            }
        }
    }
    node->used = 0;
    return 0;
}

static void cmd_help(void) {
    out("shell-sim commands:\n");
    out("  help                   show this help\n");
    out("  echo <text>            print text\n");
    out("  pwd                    print current directory\n");
    out("  cd [path]              change current directory\n");
    out("  ls [path]              list directory entries\n");
    out("  cat <path>             print file contents\n");
    out("  mkdir <path>           create directory\n");
    out("  write <path> <text>    create or overwrite a file\n");
    out("  rm <path>              remove file or empty directory\n");
    out("  uname                  print system name\n");
    out("  ps                     print process table\n");
    out("  exit | quit            leave the shell\n");
}

static void cmd_ls(const char *arg) {
    char target[FS_PATH_MAX];
    char path[FS_PATH_MAX];
    if (!arg || !arg[0]) {
        snprintf(target, sizeof(target), "%s", g_cwd);
    } else if (normalize_path(g_cwd, arg, target, sizeof(target)) != 0) {
        out("ls: path too long\n");
        return;
    }
    fs_node_t *dir = fs_find(target);
    if (!dir || !dir->is_dir) {
        out("ls: not a directory\n");
        return;
    }
    size_t base_len = strcmp(target, "/") == 0 ? 0 : strlen(target);
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!g_nodes[i].used) {
            continue;
        }
        const char *p = g_nodes[i].path;
        if (strcmp(target, "/") == 0) {
            if (p[0] != '/' || p[1] == 0 || strchr(p + 1, '/')) {
                continue;
            }
            snprintf(path, sizeof(path), "%s", p + 1);
        } else {
            if (strncmp(p, target, base_len) != 0 || p[base_len] != '/') {
                continue;
            }
            const char *rest = p + base_len + 1;
            if (!rest[0] || strchr(rest, '/')) {
                continue;
            }
            snprintf(path, sizeof(path), "%s", rest);
        }
        out(g_nodes[i].is_dir ? "d " : "- ");
        out(path);
        out(g_nodes[i].is_dir ? "/\n" : "\n");
    }
}

static int run_command(const char *line_in, int print_output) {
    char line[SH_LINE_MAX];
    snprintf(line, sizeof(line), "%s", line_in);
    trim_line(line);
    if (!line[0]) {
        return 0;
    }
    char *cmd = line;
    char *rest = cmd;
    while (*rest && !is_space_char(*rest)) {
        rest++;
    }
    if (*rest) {
        *rest++ = 0;
    }
    while (*rest && is_space_char(*rest)) {
        rest++;
    }
    if (strcmp(cmd, "help") == 0) {
        if (print_output) cmd_help();
        return 0;
    }
    if (strcmp(cmd, "echo") == 0) {
        if (print_output) {
            out(rest);
            out("\n");
        }
        return 0;
    }
    if (strcmp(cmd, "pwd") == 0) {
        if (print_output) {
            out(g_cwd);
            out("\n");
        }
        return 0;
    }
    if (strcmp(cmd, "cd") == 0) {
        char target[FS_PATH_MAX];
        if (normalize_path(g_cwd, rest, target, sizeof(target)) != 0) {
            if (print_output) out("cd: path too long\n");
            return -1;
        }
        fs_node_t *node = fs_find(target);
        if (!node || !node->is_dir) {
            if (print_output) out("cd: no such directory\n");
            return -1;
        }
        snprintf(g_cwd, sizeof(g_cwd), "%s", target);
        return 0;
    }
    if (strcmp(cmd, "ls") == 0) {
        if (print_output) cmd_ls(rest);
        return 0;
    }
    if (strcmp(cmd, "cat") == 0) {
        char path[FS_PATH_MAX];
        if (!rest[0] || normalize_path(g_cwd, rest, path, sizeof(path)) != 0) {
            if (print_output) out("cat: usage: cat <file>\n");
            return -1;
        }
        fs_node_t *node = fs_find(path);
        if (!node || node->is_dir) {
            if (print_output) out("cat: no such file\n");
            return -1;
        }
        if (print_output) out(node->data);
        return 0;
    }
    if (strcmp(cmd, "mkdir") == 0) {
        char path[FS_PATH_MAX];
        if (!rest[0] || normalize_path(g_cwd, rest, path, sizeof(path)) != 0) {
            if (print_output) out("mkdir: usage: mkdir <path>\n");
            return -1;
        }
        int rc = fs_mkdir_path(path);
        if (rc != 0 && print_output) out("mkdir: failed\n");
        return rc;
    }
    if (strcmp(cmd, "write") == 0) {
        char *arg = rest;
        while (*arg && !is_space_char(*arg)) arg++;
        if (!rest[0] || !*arg) {
            if (print_output) out("write: usage: write <path> <text>\n");
            return -1;
        }
        *arg++ = 0;
        while (*arg && is_space_char(*arg)) arg++;
        char path[FS_PATH_MAX];
        if (normalize_path(g_cwd, rest, path, sizeof(path)) != 0) {
            if (print_output) out("write: path too long\n");
            return -1;
        }
        int rc = fs_write_file(path, arg);
        if (rc != 0 && print_output) out("write: failed\n");
        return rc;
    }
    if (strcmp(cmd, "rm") == 0) {
        char path[FS_PATH_MAX];
        if (!rest[0] || normalize_path(g_cwd, rest, path, sizeof(path)) != 0) {
            if (print_output) out("rm: usage: rm <path>\n");
            return -1;
        }
        int rc = fs_remove_path(path);
        if (rc != 0 && print_output) out("rm: failed\n");
        return rc;
    }
    if (strcmp(cmd, "uname") == 0) {
        if (print_output) out("OS-Anything shell-sim (host)\n");
        return 0;
    }
    if (strcmp(cmd, "ps") == 0) {
        if (print_output) {
            out("PID PPID STATE    EXIT\n");
            out("  1    0 running  0 *\n");
        }
        return 0;
    }
    if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0) {
        g_running = 0;
        return 0;
    }
    if (print_output) {
        out("shell-sim: command not found: ");
        out(cmd);
        out("\n");
    }
    return -1;
}

static int smoke_workload(void) {
    fs_seed();
    int tasks = 0;
    int completed = 0;
    struct {
        const char *cmd;
        int expect;
    } steps[] = {
        {"echo shell-sim ok", 0},
        {"mkdir /tmp/smoke", 0},
        {"write /tmp/smoke/note hello-sim", 0},
        {"cat /tmp/smoke/note", 0},
        {"ls /tmp/smoke", 0},
        {"rm /tmp/smoke/note", 0},
        {"cat /tmp/smoke/note", -1},
        {"rm /tmp/smoke", 0},
    };
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        tasks++;
        int rc = run_command(steps[i].cmd, 0);
        if (rc == steps[i].expect) {
            completed++;
        }
    }
    printf("{\"ok\":%s,\"workload\":\"shell-smoke\",\"seed\":1,"
           "\"tasks\":%d,\"completed\":%d}\n",
           completed == tasks ? "true" : "false", tasks, completed);
    return completed == tasks ? 0 : 1;
}

static void interactive_loop(void) {
    char line[SH_LINE_MAX];
    fs_seed();
    out("OS-Anything shell-sim\n");
    out("type 'help' for commands, 'exit' to quit\n");
    while (g_running) {
        out("oa-sim> ");
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) {
            out("\n");
            break;
        }
        run_command(line, 1);
    }
}

int main(int argc, char **argv) {
    const char *workload = 0;
    int json = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) {
            workload = argv[++i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            i++;
        } else if (strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("usage: shell-sim [--workload shell-smoke] [--seed N] [--json]\n");
            return 0;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 2;
        }
    }
    (void)json;
    if (workload) {
        if (strcmp(workload, "shell-smoke") == 0) {
            return smoke_workload();
        }
        printf("{\"ok\":false,\"error\":\"unknown workload\",\"workload\":\"%s\"}\n",
               workload);
        return 2;
    }
    interactive_loop();
    return 0;
}
