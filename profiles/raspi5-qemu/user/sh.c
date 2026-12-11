/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: MIT
 * Date: 2026-12-10
 */

#define SYS_WRITE 1
#define SYS_OPEN 3
#define SYS_READ 4
#define SYS_CLOSE 5
#define SYS_WAIT 7
#define SYS_UNLINK 10
#define SYS_MKDIR 11
#define SYS_STAT 12
#define SYS_GETDENTS 13
#define SYS_RMDIR 14
#define SYS_CHDIR 15
#define SYS_GETCWD 16
#define SYS_GETPID 39
#define SYS_SPAWN 40
#define SYS_EXIT 60

#define O_RDONLY 0
#define O_WRONLY 1
#define O_CREAT 64
#define O_TRUNC 512

typedef struct {
    int type;
    unsigned long size;
} oa_stat_t;

typedef struct {
    int type;
    char name[32];
} oa_dirent_t;

static long oa_syscall(long nr, long arg) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = arg;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1) : "memory");
    return x0;
}

static long oa_syscall3(long nr, long a0, long a1, long a2) {
    register long x0 asm("x0") = nr;
    register long x1 asm("x1") = a0;
    register long x2 asm("x2") = a1;
    register long x3 asm("x3") = a2;
    asm volatile("svc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return x0;
}

static unsigned long text_len(const char *s) {
    unsigned long n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int text_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static long write_fd(int fd, const char *s, unsigned long n) {
    return oa_syscall3(SYS_WRITE, fd, (long)s, (long)n);
}

static void puts(const char *s) {
    write_fd(1, s, text_len(s));
}

static void put_num(long value) {
    char buf[24];
    int i = 0;
    if (value < 0) {
        buf[i++] = '-';
        value = -value;
    }
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        buf[i++] = tmp[--n];
    }
    write_fd(1, buf, (unsigned long)i);
}

static int read_line(char *buf, int max) {
    int len = 0;
    for (;;) {
        char c = 0;
        long n = oa_syscall3(SYS_READ, 0, (long)&c, 1);
        if (n <= 0) {
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            write_fd(1, "\n", 1);
            buf[len] = 0;
            return len;
        }
        if (c == 8 || c == 127) {
            if (len > 0) {
                len--;
                write_fd(1, "\b \b", 3);
            }
            continue;
        }
        if (len < max - 1) {
            buf[len++] = c;
            write_fd(1, &c, 1);
        }
    }
}

static int split_line(char *line, char **argv, int max) {
    int argc = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (!*p) {
            break;
        }
        if (argc >= max) {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = 0;
        }
    }
    return argc;
}

static void make_path(char *out, unsigned long size, const char *name) {
    unsigned long i = 0;
    if (name[0] == '/') {
        while (name[i] && i + 1 < size) {
            out[i] = name[i];
            i++;
        }
        out[i] = 0;
        return;
    }
    const char *prefix = "/ext2/";
    unsigned long p = 0;
    while (prefix[p] && p + 1 < size) {
        out[p] = prefix[p];
        p++;
    }
    while (name[i] && p + 1 < size) {
        out[p++] = name[i++];
    }
    out[p] = 0;
}

static void list_dir(const char *path) {
    int fd = (int)oa_syscall3(SYS_OPEN, (long)path, O_RDONLY, 0);
    if (fd < 0) {
        puts("ls: cannot open ");
        puts(path);
        puts("\n");
        return;
    }
    oa_dirent_t entries[8];
    for (;;) {
        long n = oa_syscall3(SYS_GETDENTS, fd, (long)entries, (long)sizeof(entries));
        if (n < 0) {
            puts("ls: read error ");
            put_num(n);
            puts("\n");
            break;
        }
        if (n == 0) {
            break;
        }
        long count = n / (long)sizeof(oa_dirent_t);
        for (long i = 0; i < count; i++) {
            if (entries[i].type == 2) {
                write_fd(1, "d ", 2);
            } else {
                write_fd(1, "- ", 2);
            }
            puts(entries[i].name);
            write_fd(1, "\n", 1);
        }
    }
    oa_syscall(SYS_CLOSE, fd);
}

static void cat_file(const char *path) {
    int fd = (int)oa_syscall3(SYS_OPEN, (long)path, O_RDONLY, 0);
    if (fd < 0) {
        puts("cat: cannot open ");
        puts(path);
        puts("\n");
        return;
    }
    char buf[128];
    for (;;) {
        long n = oa_syscall3(SYS_READ, fd, (long)buf, sizeof(buf));
        if (n < 0) {
            puts("cat: read error\n");
            break;
        }
        if (n == 0) {
            break;
        }
        write_fd(1, buf, (unsigned long)n);
    }
    oa_syscall(SYS_CLOSE, fd);
}

static void show_stat(const char *path) {
    oa_stat_t st;
    long rc = oa_syscall3(SYS_STAT, (long)path, (long)&st, 0);
    if (rc < 0) {
        puts("stat: cannot stat ");
        puts(path);
        puts("\n");
        return;
    }
    puts("type ");
    put_num(st.type);
    puts(" size ");
    put_num((long)st.size);
    puts("\n");
}

static int run_external(const char *name) {
    char path[64];
    make_path(path, sizeof(path), name);
    long pid = oa_syscall(SYS_SPAWN, (long)path);
    if (pid < 0) {
        puts("sh: not found: ");
        puts(name);
        puts("\n");
        return 0;
    }
    long code = oa_syscall(SYS_WAIT, pid);
    puts("[sh] exit ");
    put_num(code);
    puts("\n");
    return 1;
}

static void execute_line(char *line);

static void run_boot_script_real(void) {
    int fd = (int)oa_syscall3(SYS_OPEN, (long)"/ext2/boot.sh", O_RDONLY, 0);
    if (fd < 0) {
        return;
    }
    puts("[sh] boot script\n");
    char line[160];
    int len = 0;
    for (;;) {
        char c = 0;
        long n = oa_syscall3(SYS_READ, fd, (long)&c, 1);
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
    oa_syscall(SYS_CLOSE, fd);
}

static int file_exists(const char *path) {
    int fd = (int)oa_syscall3(SYS_OPEN, (long)path, O_RDONLY, 0);
    if (fd < 0) {
        return 0;
    }
    oa_syscall(SYS_CLOSE, fd);
    return 1;
}

static void execute_line(char *line) {
    char *argv[8];
    int argc = split_line(line, argv, 8);
    if (argc == 0) {
        return;
    }

    const char *redirect = 0;
    for (int i = 1; i < argc; i++) {
        if (text_eq(argv[i], ">")) {
            if (i + 1 < argc) {
                redirect = argv[i + 1];
            }
            argc = i;
            break;
        }
    }

    if (text_eq(argv[0], "help")) {
        puts("builtins: help echo pwd cd ls cat stat mkdir rm rmdir touch run pid exit\n");
        puts("external: commands resolve to /ext2/<name>\n");
        return;
    }
    if (text_eq(argv[0], "echo")) {
        int fd = 1;
        if (redirect) {
            fd = (int)oa_syscall3(SYS_OPEN, (long)redirect, O_WRONLY | O_CREAT | O_TRUNC, 0);
            if (fd < 0) {
                puts("sh: cannot write ");
                puts(redirect);
                puts("\n");
                return;
            }
        }
        for (int i = 1; i < argc; i++) {
            if (i > 1) {
                write_fd(fd, " ", 1);
            }
            write_fd(fd, argv[i], text_len(argv[i]));
        }
        write_fd(fd, "\n", 1);
        if (fd != 1) {
            oa_syscall(SYS_CLOSE, fd);
        }
        return;
    }
    if (text_eq(argv[0], "pwd")) {
        char cwd[64];
        long rc = oa_syscall3(SYS_GETCWD, (long)cwd, sizeof(cwd), 0);
        if (rc < 0) {
            puts("pwd: error\n");
        } else {
            puts(cwd);
            puts("\n");
        }
        return;
    }
    if (text_eq(argv[0], "cd")) {
        const char *path = argc > 1 ? argv[1] : "/";
        long rc = oa_syscall(SYS_CHDIR, (long)path);
        if (rc < 0) {
            puts("cd: cannot enter ");
            puts(path);
            puts("\n");
        }
        return;
    }
    if (text_eq(argv[0], "ls")) {
        list_dir(argc > 1 ? argv[1] : ".");
        return;
    }
    if (text_eq(argv[0], "cat")) {
        if (argc < 2) {
            puts("cat: missing path\n");
            return;
        }
        cat_file(argv[1]);
        return;
    }
    if (text_eq(argv[0], "stat")) {
        if (argc < 2) {
            puts("stat: missing path\n");
            return;
        }
        show_stat(argv[1]);
        return;
    }
    if (text_eq(argv[0], "mkdir")) {
        if (argc < 2) {
            puts("mkdir: missing path\n");
            return;
        }
        long rc = oa_syscall(SYS_MKDIR, (long)argv[1]);
        if (rc < 0) {
            puts("mkdir: error ");
            put_num(rc);
            puts("\n");
        }
        return;
    }
    if (text_eq(argv[0], "rm")) {
        if (argc < 2) {
            puts("rm: missing path\n");
            return;
        }
        long rc = oa_syscall(SYS_UNLINK, (long)argv[1]);
        if (rc < 0) {
            puts("rm: error ");
            put_num(rc);
            puts("\n");
        }
        return;
    }
    if (text_eq(argv[0], "rmdir")) {
        if (argc < 2) {
            puts("rmdir: missing path\n");
            return;
        }
        long rc = oa_syscall(SYS_RMDIR, (long)argv[1]);
        if (rc < 0) {
            puts("rmdir: error ");
            put_num(rc);
            puts("\n");
        }
        return;
    }
    if (text_eq(argv[0], "touch")) {
        if (argc < 2) {
            puts("touch: missing path\n");
            return;
        }
        int fd = (int)oa_syscall3(SYS_OPEN, (long)argv[1], O_WRONLY | O_CREAT, 0);
        if (fd < 0) {
            puts("touch: error ");
            put_num(fd);
            puts("\n");
        } else {
            oa_syscall(SYS_CLOSE, fd);
        }
        return;
    }
    if (text_eq(argv[0], "run")) {
        if (argc < 2) {
            puts("run: missing path\n");
            return;
        }
        (void)run_external(argv[1]);
        return;
    }
    if (text_eq(argv[0], "pid")) {
        put_num(oa_syscall(SYS_GETPID, 0));
        puts("\n");
        return;
    }
    if (text_eq(argv[0], "exit")) {
        oa_syscall(SYS_EXIT, 0);
        for (;;) {
        }
    }

    (void)run_external(argv[0]);
}

void _start(void) {
    puts("[sh] OS-Anything shell\n");
    if (!file_exists("/ext2/interactive")) {
        run_boot_script_real();
    }
    puts("[sh] ready\n");
    char line[160];
    for (;;) {
        puts("oa> ");
        int n = read_line(line, sizeof(line));
        if (n >= 0) {
            execute_line(line);
        }
    }
}
