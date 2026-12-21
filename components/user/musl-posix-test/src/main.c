/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * musl POSIX feature test for the monolithic EL0 port (shared with the
 * microkernel libuser backend): stdio files, descriptor I/O, stat/fstat,
 * directories, dup/dup2, memory allocation/mmap, clock/sleep and process ids.
 */

#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

static long long timespec_ms(const struct timespec *ts) {
    return (long long)ts->tv_sec * 1000LL + ts->tv_nsec / 1000000L;
}

static void atexit_report(void) {
    printf("[musl-posix-test] atexit ok\n");
}

static int test_scanf(void) {
    int n = -1;
    char word[16];
    int rc = sscanf(" 42 musl", "%d %15s", &n, word);
    return rc == 2 && n == 42 && strcmp(word, "musl") == 0;
}

static int test_stdio_file(void) {
    char line[64];
    FILE *f = fopen("/stdio.txt", "w");
    if (!f) {
        return 0;
    }
    int ok = fputs("hello\n", f) >= 0 &&
             fprintf(f, "line=%d\n", 7) > 0 &&
             fputc('!', f) != EOF &&
             fflush(f) == 0 &&
             ftell(f) == 14;
    if (fclose(f) != 0) {
        ok = 0;
    }

    f = fopen("/stdio.txt", "r");
    if (!f) {
        return 0;
    }
    memset(line, 0, sizeof(line));
    if (!fgets(line, sizeof(line), f) || strcmp(line, "hello\n") != 0) {
        ok = 0;
    }
    char rest[32];
    memset(rest, 0, sizeof(rest));
    size_t got = fread(rest, 1, sizeof(rest) - 1, f);
    if (got != 8 || memcmp(rest, "line=7\n!", 8) != 0) {
        ok = 0;
    }
    if (fseek(f, 6, SEEK_SET) != 0 || ftell(f) != 6 ||
        fgetc(f) != 'l') {
        ok = 0;
    }
    if (ungetc('x', f) != 'x' || fgetc(f) != 'x') {
        ok = 0;
    }
    rewind(f);
    if (fgetc(f) != 'h') {
        ok = 0;
    }
    if (!feof(f)) {
        char tail[32];
        (void)fread(tail, 1, sizeof(tail), f);
    }
    if (!feof(f)) {
        ok = 0;
    }
    if (fclose(f) != 0) {
        ok = 0;
    }
    return ok;
}

static int test_fd_io(void) {
    int fd = open("/fd.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 0;
    }
    int ok = write(fd, "fd-hello", 8) == 8;
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size != 8) {
        ok = 0;
    }
    if (lseek(fd, 0, SEEK_SET) != 0) {
        ok = 0;
    }
    char buf[16];
    memset(buf, 0, sizeof(buf));
    if (read(fd, buf, 8) != 8 || memcmp(buf, "fd-hello", 8) != 0) {
        ok = 0;
    }
    if (close(fd) != 0) {
        ok = 0;
    }
    memset(&st, 0, sizeof(st));
    if (stat("/fd.txt", &st) != 0 || st.st_size != 8) {
        ok = 0;
    }

    fd = open("/fd.txt", O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    int d1 = dup(fd);
    int d2 = dup2(d1, 9);
    if (d1 < 0 || d2 != 9 || lseek(d2, 0, SEEK_SET) != 0) {
        ok = 0;
    }
    memset(buf, 0, sizeof(buf));
    if (d2 >= 0 && read(d2, buf, 8) != 8) {
        ok = 0;
    }
    if (d2 < 0 || memcmp(buf, "fd-hello", 8) != 0) {
        ok = 0;
    }
    if (d2 >= 0) {
        (void)close(d2);
    }
    if (d1 >= 0) {
        (void)close(d1);
    }
    (void)close(fd);
    return ok;
}

static int test_dirs(void) {
    int ok = 1;
    if (mkdir("/musl-dir", 0755) != 0) {
        return 0;
    }
    int fd = open("/musl-dir/one.txt", O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) {
        return 0;
    }
    if (write(fd, "one", 3) != 3 || close(fd) != 0) {
        ok = 0;
    }

    DIR *dir = opendir("/musl-dir");
    int found = 0;
    if (!dir) {
        ok = 0;
    } else {
        struct dirent *de;
        while ((de = readdir(dir)) != NULL) {
            if (strcmp(de->d_name, "one.txt") == 0) {
                found = 1;
            }
        }
        if (closedir(dir) != 0) {
            ok = 0;
        }
    }
    if (!found) {
        ok = 0;
    }

    char cwd[64];
    memset(cwd, 0, sizeof(cwd));
    if (getcwd(cwd, sizeof(cwd)) == NULL || strcmp(cwd, "/") != 0) {
        ok = 0;
    }
    if (chdir("/musl-dir") != 0) {
        ok = 0;
    }
    memset(cwd, 0, sizeof(cwd));
    if (getcwd(cwd, sizeof(cwd)) == NULL ||
        strcmp(cwd, "/musl-dir") != 0) {
        ok = 0;
    }
    if (chdir("/") != 0) {
        ok = 0;
    }
    if (remove("/musl-dir/one.txt") != 0 || rmdir("/musl-dir") != 0) {
        ok = 0;
    }
    (void)unlink("/stdio.txt");
    (void)unlink("/fd.txt");
    return ok;
}

static int test_more_posix(void) {
    int fd = open("/trunc.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 0;
    }
    int ok = write(fd, "abcdef", 6) == 6;
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (ftruncate(fd, 3) != 0 || fstat(fd, &st) != 0 || st.st_size != 3) {
        ok = 0;
    }
    if (pwrite(fd, "XY", 2, 1) != 2) {
        ok = 0;
    }
    char buf[8];
    memset(buf, 0, sizeof(buf));
    if (pread(fd, buf, 3, 0) != 3 || memcmp(buf, "aXY", 3) != 0) {
        ok = 0;
    }
    if (lseek(fd, 0, SEEK_END) != 3) {
        ok = 0;
    }
    if (close(fd) != 0) {
        ok = 0;
    }
    if (truncate("/trunc.txt", 2) != 0 || stat("/trunc.txt", &st) != 0 ||
        st.st_size != 2) {
        ok = 0;
    }
    if (access("/trunc.txt", R_OK) != 0 || access("/missing", F_OK) == 0) {
        ok = 0;
    }
    if (rename("/trunc.txt", "/renamed.txt") != 0 ||
        access("/trunc.txt", F_OK) == 0 ||
        access("/renamed.txt", F_OK) != 0) {
        ok = 0;
    }
    if (unlink("/renamed.txt") != 0) {
        ok = 0;
    }
    return ok;
}

static int test_file_mmap(void) {
    int fd = open("/mmap.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 0;
    }
    int ok = write(fd, "mapped-data\n", 12) == 12 && close(fd) == 0;
    fd = open("/mmap.txt", O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    char *p = (char *)mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return 0;
    }
    if (memcmp(p, "mapped-data\n", 12) != 0) {
        ok = 0;
    }
    if (munmap(p, 4096) != 0) {
        ok = 0;
    }
    close(fd);

    fd = open("/mmap.txt", O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    p = (char *)mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return 0;
    }
    if (memcmp(p, "mapped-data\n", 12) != 0) {
        ok = 0;
    }
    p[0] = 'X';
    if (p[0] != 'X' || munmap(p, 4096) != 0) {
        ok = 0;
    }
    close(fd);
    fd = open("/mmap.txt", O_RDONLY);
    if (fd >= 0) {
        char c = 0;
        if (read(fd, &c, 1) != 1 || c != 'm') {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    unlink("/mmap.txt");
    return ok;
}

static int test_misc(void) {
    struct utsname uts;
    memset(&uts, 0, sizeof(uts));
    if (uname(&uts) != 0 || strcmp(uts.sysname, "OS-Anything") != 0 ||
        strcmp(uts.machine, "aarch64") != 0) {
        return 0;
    }
    mode_t old = umask(027);
    if (old != 022 || umask(old) != 027) {
        return 0;
    }
    if (sysconf(_SC_PAGESIZE) != 4096 || getpagesize() != 4096 ||
        isatty(1) == 0 || isatty(9) != 0) {
        return 0;
    }
    int fd = open("/misc.txt", O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) {
        return 0;
    }
    int ok = fchmod(fd, 0600) == 0 && fchown(fd, 0, 0) == 0 &&
             close(fd) == 0 && chmod("/misc.txt", 0644) == 0 &&
             chown("/misc.txt", 0, 0) == 0;
    unlink("/misc.txt");
    return ok;
}

static int test_pipe(void) {
    int fds[2] = {-1, -1};
    if (pipe(fds) != 0 || fds[0] < 3 || fds[1] < 3 ||
        fds[0] == fds[1]) {
        return 0;
    }
    char out[] = "pipe-data";
    char in[16];
    memset(in, 0, sizeof(in));
    int ok = write(fds[1], out, 9) == 9 &&
             read(fds[0], in, 9) == 9 &&
             memcmp(in, "pipe-data", 9) == 0;
    if (close(fds[1]) != 0 || read(fds[0], in, sizeof(in)) != 0) {
        ok = 0;
    }
    if (close(fds[0]) != 0) {
        ok = 0;
    }
    int p2[2] = {-1, -1};
    if (pipe2(p2, O_CLOEXEC) == 0) {
        if (write(p2[1], "x", 1) != 1 || read(p2[0], in, 1) != 1 ||
            in[0] != 'x') {
            ok = 0;
        }
        close(p2[0]);
        close(p2[1]);
    } else {
        ok = 0;
    }
    return ok;
}

static int test_env(void) {
    clearenv();
    if (getenv("OA_TEST") != NULL) {
        return 0;
    }
    if (setenv("OA_TEST", "42", 1) != 0 ||
        strcmp(getenv("OA_TEST"), "42") != 0) {
        return 0;
    }
    if (setenv("OA_TEST", "43", 0) != 0 ||
        strcmp(getenv("OA_TEST"), "42") != 0) {
        return 0;
    }
    if (setenv("OA_TEST", "43", 1) != 0 ||
        strcmp(getenv("OA_TEST"), "43") != 0) {
        return 0;
    }
    char put[] = "OA_TEST=put";
    if (putenv(put) != 0 || strcmp(getenv("OA_TEST"), "put") != 0) {
        return 0;
    }
    if (unsetenv("OA_TEST") != 0 || getenv("OA_TEST") != NULL) {
        return 0;
    }
    return 1;
}

static int test_memory(void) {
    char *p = malloc(128);
    if (!p) {
        return 0;
    }
    strcpy(p, "malloc");
    char *q = realloc(p, 256);
    if (!q) {
        free(p);
        return 0;
    }
    int *z = calloc(16, sizeof(int));
    if (!z) {
        free(q);
        return 0;
    }
    int ok = strcmp(q, "malloc") == 0 && z[15] == 0;
    free(z);
    free(q);

    char *big = malloc(128 * 1024);
    if (!big) {
        return 0;
    }
    big[0] = 11;
    big[128 * 1024 - 1] = 22;
    if (big[0] != 11 || big[128 * 1024 - 1] != 22) {
        ok = 0;
    }
    free(big);

    void *map = mmap(NULL, 8192, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED) {
        return 0;
    }
    volatile unsigned char *mem = (volatile unsigned char *)map;
    mem[0] = 0x5a;
    mem[8191] = 0xa5;
    if (mem[0] != 0x5a || mem[8191] != 0xa5 ||
        mprotect(map, 4096, PROT_READ) != 0 ||
        munmap(map, 8192) != 0) {
        ok = 0;
    }
    return ok;
}

static int test_time(void) {
    struct timespec t1;
    struct timespec t2;
    if (clock_gettime(CLOCK_MONOTONIC, &t1) != 0) {
        return 0;
    }
    struct timespec req;
    req.tv_sec = 0;
    req.tv_nsec = 250000000L;
    if (nanosleep(&req, NULL) != 0 ||
        clock_gettime(CLOCK_MONOTONIC, &t2) != 0) {
        return 0;
    }
    return timespec_ms(&t2) >= timespec_ms(&t1) + 200;
}

int main(void) {
    printf("[musl-posix-test] start\n");

    int scanf_ok = test_scanf();
    printf("[musl-posix-test] scanf %s\n", scanf_ok ? "ok" : "fail");

    int stdio_ok = test_stdio_file();
    printf("[musl-posix-test] stdio %s\n", stdio_ok ? "ok" : "fail");

    int fd_ok = test_fd_io();
    printf("[musl-posix-test] fd %s\n", fd_ok ? "ok" : "fail");

    int extra_ok = test_more_posix();
    printf("[musl-posix-test] posix-extra %s\n",
           extra_ok ? "ok" : "fail");

    int dir_ok = test_dirs();
    printf("[musl-posix-test] dir %s\n", dir_ok ? "ok" : "fail");

    int mem_ok = test_memory();
    printf("[musl-posix-test] memory %s\n", mem_ok ? "ok" : "fail");

    int fmap_ok = test_file_mmap();
    printf("[musl-posix-test] file-mmap %s\n", fmap_ok ? "ok" : "fail");

    int time_ok = test_time();
    printf("[musl-posix-test] time %s\n", time_ok ? "ok" : "fail");

    int process_ok = getpid() > 0 && gettid() > 0;
    printf("[musl-posix-test] process %s\n", process_ok ? "ok" : "fail");

    int env_ok = test_env();
    printf("[musl-posix-test] env %s\n", env_ok ? "ok" : "fail");

    int misc_ok = test_misc();
    printf("[musl-posix-test] misc %s\n", misc_ok ? "ok" : "fail");

    int pipe_ok = test_pipe();
    printf("[musl-posix-test] pipe %s\n", pipe_ok ? "ok" : "fail");

    (void)atexit(atexit_report);
    printf("[musl-posix-test] done\n");
    exit(0);
}
