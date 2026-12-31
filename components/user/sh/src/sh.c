/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#include "libuser.h"

static char *g_envp[] = {"PATH=/ext2", "HOME=/", 0};

#define SH_MAX_JOBS 4

typedef struct {
    int used;
    int done;
    int stopped;
    int count;
    int pids[4];
} oa_job_t;

static oa_job_t g_jobs[SH_MAX_JOBS];

static int job_add(long *pids, int count) {
    if (count <= 0) {
        return -1;
    }
    for (int i = 0; i < SH_MAX_JOBS; i++) {
        if (!g_jobs[i].used) {
            g_jobs[i].used = 1;
            g_jobs[i].done = 0;
            g_jobs[i].stopped = 0;
            g_jobs[i].count = count < 4 ? count : 4;
            for (int j = 0; j < g_jobs[i].count; j++) {
                g_jobs[i].pids[j] = (int)pids[j];
            }
            oa_puts("[");
            oa_put_num(i + 1);
            oa_puts("] started\n");
            return i + 1;
        }
    }
    oa_puts("sh: too many jobs\n");
    return -1;
}

static void job_reap(void) {
    for (int i = 0; i < SH_MAX_JOBS; i++) {
        oa_job_t *job = &g_jobs[i];
        if (!job->used || job->done) {
            continue;
        }
        int alive = 0;
        for (int j = 0; j < job->count; j++) {
            if (job->pids[j] <= 0) {
                continue;
            }
            long rc = oa_wait_nohang(job->pids[j]);
            if (rc == -11) {
                alive = 1;
            } else {
                job->pids[j] = -1;
            }
        }
        if (!alive) {
            job->done = 1;
            oa_puts("[");
            oa_put_num(i + 1);
            oa_puts("] done\n");
        }
    }
}

static void job_list(void) {
    for (int i = 0; i < SH_MAX_JOBS; i++) {
        oa_job_t *job = &g_jobs[i];
        if (!job->used) {
            continue;
        }
        oa_puts("[");
        oa_put_num(i + 1);
        oa_puts("] ");
        oa_puts(job->done ? "done" : (job->stopped ? "stopped" : "running"));
        for (int j = 0; j < job->count; j++) {
            if (job->pids[j] > 0) {
                oa_puts(" ");
                oa_put_num(job->pids[j]);
            }
        }
        oa_puts("\n");
    }
}

static void job_fg(int id) {
    if (id < 1 || id > SH_MAX_JOBS || !g_jobs[id - 1].used) {
        oa_puts("fg: no such job\n");
        return;
    }
    oa_job_t *job = &g_jobs[id - 1];
    if (job->stopped) {
        for (int j = 0; j < job->count; j++) {
            if (job->pids[j] > 0) {
                oa_kill(job->pids[j], 18);
            }
        }
        job->stopped = 0;
    }
    if (!job->done) {
        for (int j = 0; j < job->count; j++) {
            if (job->pids[j] > 0) {
                oa_syscall(OA_SYS_WAIT, job->pids[j]);
                job->pids[j] = -1;
            }
        }
        job->done = 1;
    }
    oa_puts("[");
    oa_put_num(id);
    oa_puts("] done\n");
    job->used = 0;
}

static void job_stop(int id) {
    if (id < 1 || id > SH_MAX_JOBS || !g_jobs[id - 1].used) {
        oa_puts("stop: no such job\n");
        return;
    }
    oa_job_t *job = &g_jobs[id - 1];
    if (job->done) {
        oa_puts("stop: job already done\n");
        return;
    }
    for (int j = 0; j < job->count; j++) {
        if (job->pids[j] > 0) {
            oa_kill(job->pids[j], 19);
        }
    }
    job->stopped = 1;
    oa_puts("[");
    oa_put_num(id);
    oa_puts("] stopped\n");
}

static void job_bg(int id) {
    if (id < 1 || id > SH_MAX_JOBS || !g_jobs[id - 1].used) {
        oa_puts("bg: no such job\n");
        return;
    }
    oa_job_t *job = &g_jobs[id - 1];
    if (job->done) {
        oa_puts("bg: job already done\n");
        return;
    }
    for (int j = 0; j < job->count; j++) {
        if (job->pids[j] > 0) {
            oa_kill(job->pids[j], 18);
        }
    }
    job->stopped = 0;
    oa_puts("[");
    oa_put_num(id);
    oa_puts("] running\n");
}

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

static void uname_field(const char *text, int *first) {
    if (!*first) {
        oa_write(1, " ", 1);
    }
    *first = 0;
    if (text) {
        oa_write(1, text, oa_strlen(text));
    }
}

static void uname_builtin(int argc, char **argv) {
    oa_utsname_t u;
    if (oa_uname(&u) != 0) {
        oa_puts("uname: error\n");
        return;
    }
    unsigned int fields = 0;
    const unsigned int F_SYS = 1U;
    const unsigned int F_NODE = 2U;
    const unsigned int F_REL = 4U;
    const unsigned int F_VER = 8U;
    const unsigned int F_MACH = 16U;
    if (argc <= 1) {
        fields = F_SYS;
    } else {
        for (int i = 1; i < argc; i++) {
            const char *arg = argv[i];
            if (!arg || arg[0] != '-' || !arg[1]) {
                oa_puts("uname: usage uname [-asnrvm] [--all]\n");
                return;
            }
            if (oa_str_eq(arg, "--all")) {
                fields = F_SYS | F_NODE | F_REL | F_VER | F_MACH;
                continue;
            }
            for (const char *p = arg + 1; *p; p++) {
                switch (*p) {
                case 'a':
                    fields = F_SYS | F_NODE | F_REL | F_VER | F_MACH;
                    break;
                case 's':
                    fields |= F_SYS;
                    break;
                case 'n':
                    fields |= F_NODE;
                    break;
                case 'r':
                    fields |= F_REL;
                    break;
                case 'v':
                    fields |= F_VER;
                    break;
                case 'm':
                    fields |= F_MACH;
                    break;
                case 'o':
                    fields |= F_SYS;
                    break;
                default:
                    oa_puts("uname: usage uname [-asnrvm] [--all]\n");
                    return;
                }
            }
        }
    }
    int first = 1;
    if (fields & F_SYS) {
        uname_field(u.sysname, &first);
    }
    if (fields & F_NODE) {
        uname_field(u.nodename, &first);
    }
    if (fields & F_REL) {
        uname_field(u.release, &first);
    }
    if (fields & F_VER) {
        uname_field(u.version, &first);
    }
    if (fields & F_MACH) {
        uname_field(u.machine, &first);
    }
    oa_write(1, "\n", 1);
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

static long spawn_external(char **argv, int in_fd, int out_fd, int err_fd) {
    if (!argv || !argv[0]) {
        return -22;
    }
    char path[64];
    oa_make_path(path, sizeof(path), argv[0]);
    long pid = oa_syscall6(OA_SYS_SPAWN,
                           (long)path,
                           (long)argv,
                           (long)g_envp,
                           in_fd,
                           out_fd,
                           err_fd);
    if (pid < 0) {
        oa_puts("sh: not found: ");
        oa_puts(argv[0]);
        oa_puts("\n");
    }
    return pid;
}

static int run_external(char **argv, int in_fd, int out_fd, int err_fd, int background) {
    long pid = spawn_external(argv, in_fd, out_fd, err_fd);
    if (pid < 0) {
        return 0;
    }
    if (background) {
        (void)oa_setaffinity((int)pid, 1);
        long pids[1] = {pid};
        job_add(pids, 1);
        return 1;
    }
    long code = oa_syscall(OA_SYS_WAIT, pid);
    oa_puts("[sh] exit ");
    oa_put_num(code);
    oa_puts("\n");
    return 1;
}

static int split_pipes(char *line, char **stages, int max) {
    int count = 0;
    char *p = line;
    while (*p && count < max) {
        stages[count++] = p;
        while (*p && *p != '|') {
            p++;
        }
        if (*p == '|') {
            *p++ = 0;
        } else {
            break;
        }
    }
    return count;
}

static int open_redirect_in(const char *path);
static int open_redirect_out(const char *path);

static void run_pipeline(char **stages, int count, int background) {
    long pids[4];
    int pid_count = 0;
    int previous = -1;
    for (int i = 0; i < count; i++) {
        int fds[2] = {-1, -1};
        if (i + 1 < count) {
            if (oa_pipe(fds) < 0) {
                oa_puts("sh: pipe failed\n");
                break;
            }
        }
        char *argv[8];
        int argc = oa_split_line(stages[i], argv, 8);
        const char *in_path = 0;
        const char *out_path = 0;
        const char *err_path = 0;
        int kept = 1;
        for (int a = 1; a < argc; a++) {
            if (oa_str_eq(argv[a], "<")) {
                if (a + 1 < argc) {
                    in_path = argv[a + 1];
                    a++;
                }
            } else if (oa_str_eq(argv[a], "2>")) {
                if (a + 1 < argc) {
                    err_path = argv[a + 1];
                    a++;
                }
            } else if (oa_str_eq(argv[a], ">")) {
                if (a + 1 < argc) {
                    out_path = argv[a + 1];
                    a++;
                }
            } else {
                argv[kept++] = argv[a];
            }
        }
        argc = kept;
        argv[argc] = 0;
        if (argc == 0) {
            oa_puts("sh: empty pipe stage\n");
        } else {
            int in_fd = previous;
            int explicit_in = open_redirect_in(in_path);
            if (explicit_in >= 0) {
                in_fd = explicit_in;
            }
            int explicit_out = open_redirect_out(out_path);
            int out_fd = explicit_out >= 0 ? explicit_out : (i + 1 < count ? fds[1] : -1);
            int explicit_err = open_redirect_out(err_path);
            long pid = spawn_external(argv, in_fd, out_fd, explicit_err);
            if (pid >= 0 && pid_count < 4) {
                pids[pid_count++] = pid;
            }
            if (explicit_in >= 0) {
                oa_syscall(OA_SYS_CLOSE, explicit_in);
            }
            if (explicit_out >= 0) {
                oa_syscall(OA_SYS_CLOSE, explicit_out);
            }
            if (explicit_err >= 0) {
                oa_syscall(OA_SYS_CLOSE, explicit_err);
            }
        }
        if (previous >= 0) {
            oa_syscall(OA_SYS_CLOSE, previous);
            previous = -1;
        }
        if (i + 1 < count) {
            oa_syscall(OA_SYS_CLOSE, fds[1]);
            previous = fds[0];
        }
    }
    if (previous >= 0) {
        oa_syscall(OA_SYS_CLOSE, previous);
    }
    if (pid_count > 0) {
        if (background) {
            for (int i = 0; i < pid_count; i++) {
                (void)oa_setaffinity((int)pids[i], 1);
            }
            job_add(pids, pid_count);
        } else {
            for (int i = 0; i < pid_count; i++) {
                oa_syscall(OA_SYS_WAIT, pids[i]);
            }
        }
    }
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

static int open_redirect_in(const char *path) {
    if (!path) {
        return -1;
    }
    int fd = (int)oa_syscall3(OA_SYS_OPEN, (long)path, OA_O_RDONLY, 0);
    if (fd < 0) {
        oa_puts("sh: cannot read ");
        oa_puts(path);
        oa_puts("\n");
    }
    return fd;
}

static int open_redirect_out(const char *path) {
    if (!path) {
        return -1;
    }
    int fd = (int)oa_syscall3(OA_SYS_OPEN,
                              (long)path,
                              OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC,
                              0);
    if (fd < 0) {
        oa_puts("sh: cannot write ");
        oa_puts(path);
        oa_puts("\n");
    }
    return fd;
}

static void execute_line(char *line) {
    job_reap();
    unsigned long len = oa_strlen(line);
    while (len > 0) {
        char c = line[len - 1];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            line[--len] = 0;
        } else {
            break;
        }
    }
    int background = 0;
    if (len > 0 && line[len - 1] == '&') {
        background = 1;
        line[--len] = 0;
        while (len > 0 && (line[len - 1] == ' ' || line[len - 1] == '\t')) {
            line[--len] = 0;
        }
    }
    char *stages[4];
    int stage_count = split_pipes(line, stages, 4);
    if (stage_count > 1) {
        run_pipeline(stages, stage_count, background);
        return;
    }

    char *argv[8];
    int argc = oa_split_line(line, argv, 8);
    if (argc == 0) {
        return;
    }

    const char *redirect_in = 0;
    const char *redirect_out = 0;
    const char *redirect_err = 0;
    int kept = 1;
    for (int i = 1; i < argc; i++) {
        if (oa_str_eq(argv[i], ">")) {
            if (i + 1 < argc) {
                redirect_out = argv[i + 1];
                i++;
            }
        } else if (oa_str_eq(argv[i], "2>")) {
            if (i + 1 < argc) {
                redirect_err = argv[i + 1];
                i++;
            }
        } else if (oa_str_eq(argv[i], "<")) {
            if (i + 1 < argc) {
                redirect_in = argv[i + 1];
                i++;
            }
        } else {
            argv[kept++] = argv[i];
        }
    }
    argc = kept;
    argv[argc] = 0;

    if (oa_str_eq(argv[0], "help")) {
        oa_puts("builtins: help echo pwd uname cd ls cat stat mkdir rm rmdir touch run exec pid ps poweroff jobs fg stop bg exit\n");
        oa_puts("external: commands resolve to /ext2/<name>\n");
        oa_puts("pipes: cmd1 | cmd2 (external commands)\n");
        oa_puts("background: cmd &\n");
        return;
    }
    if (oa_str_eq(argv[0], "echo")) {
        int fd = 1;
        if (redirect_out) {
            fd = open_redirect_out(redirect_out);
            if (fd < 0) {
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
    if (oa_str_eq(argv[0], "uname")) {
        uname_builtin(argc, argv);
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
    if (oa_str_eq(argv[0], "cat") && !redirect_in && !redirect_out) {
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
        int in_fd = open_redirect_in(redirect_in);
        int out_fd = open_redirect_out(redirect_out);
        int err_fd = open_redirect_out(redirect_err);
        (void)run_external(&argv[1], in_fd, out_fd, err_fd, background);
        if (in_fd >= 0) {
            oa_syscall(OA_SYS_CLOSE, in_fd);
        }
        if (out_fd >= 0) {
            oa_syscall(OA_SYS_CLOSE, out_fd);
        }
        if (err_fd >= 0) {
            oa_syscall(OA_SYS_CLOSE, err_fd);
        }
        return;
    }
    if (oa_str_eq(argv[0], "jobs")) {
        job_list();
        return;
    }
    if (oa_str_eq(argv[0], "fg")) {
        int id = 0;
        if (argc > 1) {
            for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++) {
                id = id * 10 + (*p - '0');
            }
        }
        if (id <= 0) {
            oa_puts("fg: usage fg <job>\n");
            return;
        }
        job_fg(id);
        return;
    }
    if (oa_str_eq(argv[0], "stop")) {
        int id = 0;
        if (argc > 1) {
            for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++) {
                id = id * 10 + (*p - '0');
            }
        }
        if (id <= 0) {
            oa_puts("stop: usage stop <job>\n");
            return;
        }
        job_stop(id);
        return;
    }
    if (oa_str_eq(argv[0], "bg")) {
        int id = 0;
        if (argc > 1) {
            for (const char *p = argv[1]; *p >= '0' && *p <= '9'; p++) {
                id = id * 10 + (*p - '0');
            }
        }
        if (id <= 0) {
            oa_puts("bg: usage bg <job>\n");
            return;
        }
        job_bg(id);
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
    if (oa_str_eq(argv[0], "ps")) {
        char buf[512];
        long n = oa_ps(buf, sizeof(buf));
        if (n > 0) {
            oa_write(1, buf, (unsigned long)n);
        } else {
            oa_puts("ps: error ");
            oa_put_num(n);
            oa_puts("\n");
        }
        return;
    }
    if (oa_str_eq(argv[0], "poweroff")) {
        oa_puts("[sh] poweroff\n");
        oa_poweroff();
        oa_puts("[sh] poweroff failed\n");
        return;
    }
    if (oa_str_eq(argv[0], "exit")) {
        oa_syscall(OA_SYS_EXIT, 0);
        for (;;) {
        }
    }

    int in_fd = open_redirect_in(redirect_in);
    int out_fd = open_redirect_out(redirect_out);
    int err_fd = open_redirect_out(redirect_err);
    (void)run_external(argv, in_fd, out_fd, err_fd, background);
    if (in_fd >= 0) {
        oa_syscall(OA_SYS_CLOSE, in_fd);
    }
    if (out_fd >= 0) {
        oa_syscall(OA_SYS_CLOSE, out_fd);
    }
    if (err_fd >= 0) {
        oa_syscall(OA_SYS_CLOSE, err_fd);
    }
}

static int g_shell_started = 0;
static int g_prompt_shown = 0;

int main(int argc, char **argv, char **envp) {
    (void)argc;
    (void)argv;
    (void)envp;
    if (!g_shell_started) {
        oa_puts("[sh] OS-Anything shell\n");
        if (!file_exists("/ext2/interactive")) {
            run_boot_script_real();
        }
        oa_puts("[sh] ready\n");
        g_shell_started = 1;
    }
    char line[160];
    for (;;) {
        job_reap();
        if (!g_prompt_shown) {
            oa_puts("oa> ");
            g_prompt_shown = 1;
        }
        int n = oa_read_line(line, sizeof(line));
        if (n >= 0) {
            g_prompt_shown = 0;
            execute_line(line);
        }
    }
}
