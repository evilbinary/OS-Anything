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
#include <locale.h>
#include <poll.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ipc.h>
#include <sys/msg.h>
#include <sys/select.h>
#include <sys/sem.h>
#include <sys/shm.h>
#include <sys/signalfd.h>
#include <sys/syscall.h>
#include <sys/timerfd.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <stdint.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>

extern void musl_run_pthread_tests(void);
extern void musl_run_ltp_posix_time_tests(void);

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
        char shared = 0;
        if (read(fd, &shared, 1) != 0 ||
            lseek(fd, 0, SEEK_CUR) != 8) {
            ok = 0;
        }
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
    int ok = fchmod(fd, 0600) == 0 && fchown(fd, 1000, 2000) == 0;
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (fstat(fd, &st) != 0 || (st.st_mode & 07777) != 0600 ||
        st.st_uid != 1000 || st.st_gid != 2000) {
        ok = 0;
    }
    if (close(fd) != 0 || chmod("/misc.txt", 0640) != 0 ||
        chown("/misc.txt", 0, 0) != 0 || lchown("/misc.txt", 0, 0) != 0) {
        ok = 0;
    }
    memset(&st, 0, sizeof(st));
    if (stat("/misc.txt", &st) != 0 || (st.st_mode & 07777) != 0640 ||
        st.st_uid != 0 || st.st_gid != 0) {
        ok = 0;
    }
    fd = open("/misc.txt", O_RDWR);
    if (fd < 3) {
        ok = 0;
    } else {
        int fl = fcntl(fd, F_GETFL);
        if (fl < 0 || (fl & O_ACCMODE) != O_RDWR) {
            ok = 0;
        }
        if (fcntl(fd, F_SETFD, FD_CLOEXEC) != 0 ||
            (fcntl(fd, F_GETFD) & FD_CLOEXEC) == 0) {
            ok = 0;
        }
        if (fcntl(fd, F_SETFL, fl | O_APPEND) != 0 ||
            (fcntl(fd, F_GETFL) & O_APPEND) == 0) {
            ok = 0;
        }
        if (fsync(fd) != 0) {
            ok = 0;
        }
        int dupfd = (int)fcntl(fd, F_DUPFD, 10);
        if (dupfd < 10 || close(dupfd) != 0) {
            ok = 0;
        }
        if (close(fd) != 0) {
            ok = 0;
        }
    }
    errno = 0;
    if (fcntl(31, F_GETFD) != -1 || errno != EBADF) {
        ok = 0;
    }
    if (getuid() != 0 || geteuid() != 0 || getgid() != 0 || getegid() != 0) {
        ok = 0;
    }
    unlink("/misc.txt");
    return ok;
}

static int test_anonfd(void) {
    int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (efd < 0) {
        return 0;
    }
    int ok = 1;
    uint64_t one = 1;
    uint64_t val = 0;
    struct pollfd pfd;
    pfd.fd = efd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (write(efd, &one, sizeof(one)) != 8 ||
        poll(&pfd, 1, 0) != 1 || !(pfd.revents & POLLIN) ||
        read(efd, &val, sizeof(val)) != 8 || val != 1) {
        ok = 0;
    }
    errno = 0;
    if (read(efd, &val, sizeof(val)) != -1 || errno != EAGAIN) {
        ok = 0;
    }
    close(efd);

    int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (tfd < 0) {
        return 0;
    }
    struct itimerspec its;
    memset(&its, 0, sizeof(its));
    its.it_value.tv_nsec = 5000000L;
    if (timerfd_settime(tfd, 0, &its, NULL) != 0) {
        ok = 0;
    }
    pfd.fd = tfd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 100) != 1 || !(pfd.revents & POLLIN)) {
        ok = 0;
    }
    uint64_t exp = 0;
    if (read(tfd, &exp, sizeof(exp)) != 8 || exp == 0) {
        ok = 0;
    }
    close(tfd);

    int pfd2 = (int)syscall(SYS_pidfd_open, getpid(), 0);
    if (pfd2 < 0) {
        return 0;
    }
    if (syscall(SYS_pidfd_send_signal, pfd2, 0, 0, 0) != 0) {
        ok = 0;
    }
    int fds[2] = {-1, -1};
    if (pipe(fds) != 0) {
        ok = 0;
    } else {
        long dupfd = syscall(SYS_pidfd_getfd, pfd2, fds[0], 0);
        if (dupfd < 0) {
            ok = 0;
        } else {
            close((int)dupfd);
        }
        close(fds[0]);
        close(fds[1]);
    }
    close(pfd2);
    return ok;
}

static int test_ipc(void) {
    int ok = 1;
    int sid = semget(0x4f41, 2, IPC_CREAT | 0666);
    if (sid < 0) {
        return 0;
    }
    unsigned short init[2] = {1, 2};
    unsigned short out[2] = {0, 0};
    if (semctl(sid, 0, SETALL, init) != 0) {
        ok = 0;
    }
    struct sembuf ops[2];
    memset(ops, 0, sizeof(ops));
    ops[0].sem_num = 0;
    ops[0].sem_op = -1;
    ops[0].sem_flg = IPC_NOWAIT;
    ops[1].sem_num = 1;
    ops[1].sem_op = 1;
    ops[1].sem_flg = 0;
    if (semop(sid, ops, 2) != 0 ||
        semctl(sid, 0, GETALL, out) != 0 || out[0] != 0 || out[1] != 3) {
        ok = 0;
    }
    ops[0].sem_op = -1;
    errno = 0;
    if (semop(sid, ops, 1) != -1 || errno != EAGAIN) {
        ok = 0;
    }
    if (semctl(sid, 0, IPC_RMID, 0) != 0) {
        ok = 0;
    }

    int shmid = shmget(0x4f42, 4096, IPC_CREAT | 0666);
    if (shmid < 0) {
        return 0;
    }
    char *shm = (char *)shmat(shmid, NULL, 0);
    if (shm == (char *)-1) {
        ok = 0;
    } else {
        memcpy(shm, "shm-data", 9);
        struct shmid_ds ds;
        memset(&ds, 0, sizeof(ds));
        if (shmctl(shmid, IPC_STAT, &ds) != 0 || ds.shm_segsz != 4096) {
            ok = 0;
        }
        if (shmdt(shm) != 0) {
            ok = 0;
        }
        char *again = (char *)shmat(shmid, NULL, 0);
        if (again == (char *)-1 || memcmp(again, "shm-data", 9) != 0) {
            ok = 0;
        } else {
            shmdt(again);
        }
    }
    if (shmctl(shmid, IPC_RMID, NULL) != 0) {
        ok = 0;
    }

    int qid = msgget(0x4f43, IPC_CREAT | 0666);
    if (qid < 0) {
        return 0;
    }
    struct {
        long mtype;
        char text[32];
    } msg, got;
    memset(&msg, 0, sizeof(msg));
    memset(&got, 0, sizeof(got));
    msg.mtype = 3;
    memcpy(msg.text, "msg-data", 9);
    if (msgsnd(qid, &msg, 8, 0) != 0 ||
        msgrcv(qid, &got, sizeof(got.text), 0, 0) != 8 ||
        got.mtype != 3 || memcmp(got.text, "msg-data", 8) != 0) {
        ok = 0;
    }
    if (msgctl(qid, IPC_RMID, NULL) != 0) {
        ok = 0;
    }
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

static int test_shared_mmap(void) {
    int fd = open("/shared-map.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 0;
    }
    int ok = write(fd, "shared-data\n", 12) == 12 && close(fd) == 0;
    fd = open("/shared-map.txt", O_RDWR);
    if (fd < 0) {
        return 0;
    }
    char *p = (char *)mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED,
                           fd, 0);
    if (p == MAP_FAILED) {
        close(fd);
        return 0;
    }
    if (memcmp(p, "shared-data\n", 12) != 0) {
        ok = 0;
    }
    p[0] = 'S';
    p[7] = 'D';
    if (msync(p, 4096, MS_SYNC) != 0 || munmap(p, 4096) != 0) {
        ok = 0;
    }
    close(fd);
    fd = open("/shared-map.txt", O_RDONLY);
    if (fd >= 0) {
        char buf[16];
        memset(buf, 0, sizeof(buf));
        if (read(fd, buf, 12) != 12 || memcmp(buf, "Shared-Data\n", 12) != 0) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    fd = open("/shared-map.txt", O_RDWR);
    if (fd >= 0) {
        p = (char *)mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED) {
            p[0] = 'X';
            if (munmap(p, 4096) != 0) {
                ok = 0;
            }
        } else {
            ok = 0;
        }
        close(fd);
    }
    fd = open("/shared-map.txt", O_RDONLY);
    if (fd >= 0) {
        char c = 0;
        if (read(fd, &c, 1) != 1 || c != 'X') {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    unlink("/shared-map.txt");
    return ok;
}

static volatile sig_atomic_t g_test_signal_seen;

static void test_signal_handler(int sig) {
    g_test_signal_seen = sig;
}

static int test_signals(void) {
    struct sigaction act;
    memset(&act, 0, sizeof(act));
    act.sa_handler = test_signal_handler;
    sigemptyset(&act.sa_mask);
    if (sigaction(SIGUSR1, &act, NULL) != 0) {
        return 0;
    }
    g_test_signal_seen = 0;
    if (raise(SIGUSR1) != 0 || g_test_signal_seen != SIGUSR1) {
        return 0;
    }
    sigset_t set;
    sigset_t old;
    sigemptyset(&set);
    sigaddset(&set, SIGUSR1);
    if (sigprocmask(SIG_BLOCK, &set, &old) != 0) {
        return 0;
    }
    g_test_signal_seen = 0;
    if (raise(SIGUSR1) != 0 || g_test_signal_seen != 0) {
        return 0;
    }
    sigset_t pending;
    if (sigpending(&pending) != 0 || !sigismember(&pending, SIGUSR1)) {
        return 0;
    }
    if (sigprocmask(SIG_SETMASK, &old, NULL) != 0 ||
        g_test_signal_seen != SIGUSR1) {
        return 0;
    }
    if (signal(SIGUSR2, SIG_IGN) == SIG_ERR || raise(SIGUSR2) != 0) {
        return 0;
    }
    if (signal(SIGUSR2, SIG_DFL) == SIG_ERR) {
        return 0;
    }
    static char altstack_mem[16384];
    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp = altstack_mem;
    ss.ss_size = sizeof(altstack_mem);
    stack_t cur;
    memset(&cur, 0, sizeof(cur));
    if (sigaltstack(&ss, NULL) != 0 || sigaltstack(NULL, &cur) != 0 ||
        cur.ss_sp != altstack_mem || cur.ss_flags != 0 ||
        cur.ss_size != sizeof(altstack_mem)) {
        return 0;
    }
    ss.ss_flags = SS_DISABLE;
    if (sigaltstack(&ss, NULL) != 0 || sigaltstack(NULL, &cur) != 0 ||
        !(cur.ss_flags & SS_DISABLE)) {
        return 0;
    }

    sigset_t wait_set;
    sigset_t wait_saved;
    sigemptyset(&wait_set);
    sigaddset(&wait_set, SIGUSR1);
    if (sigprocmask(SIG_BLOCK, &wait_set, &wait_saved) != 0) {
        return 0;
    }
    int sfd = signalfd(-1, &wait_set, SFD_NONBLOCK | SFD_CLOEXEC);
    if (sfd < 0) {
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    g_test_signal_seen = 0;
    if (raise(SIGUSR1) != 0 || g_test_signal_seen != 0) {
        (void)close(sfd);
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    struct signalfd_siginfo ssi;
    memset(&ssi, 0, sizeof(ssi));
    int sfd_ok =
        read(sfd, &ssi, sizeof(ssi)) == (ssize_t)sizeof(ssi) &&
        ssi.ssi_signo == SIGUSR1 && ssi.ssi_pid == (uint32_t)getpid();
    errno = 0;
    if (!sfd_ok || read(sfd, &ssi, sizeof(ssi)) != -1 || errno != EAGAIN) {
        (void)close(sfd);
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    (void)close(sfd);
    siginfo_t si;
    memset(&si, 0, sizeof(si));
    struct timespec zero_timeout = {0, 0};
    errno = 0;
    if (sigtimedwait(&wait_set, &si, &zero_timeout) != -1 ||
        errno != EAGAIN) {
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    if (raise(SIGUSR1) != 0) {
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    if (sigtimedwait(&wait_set, &si, &zero_timeout) != SIGUSR1 ||
        si.si_signo != SIGUSR1 || si.si_pid != getpid()) {
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    if (raise(SIGUSR1) != 0) {
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    int waited_sig = 0;
    if (sigwait(&wait_set, &waited_sig) != 0 || waited_sig != SIGUSR1) {
        (void)sigprocmask(SIG_SETMASK, &wait_saved, NULL);
        return 0;
    }
    if (sigprocmask(SIG_SETMASK, &wait_saved, NULL) != 0) {
        return 0;
    }
    return 1;
}

static int signal_mark_ready(const char *path) {
    int fd = open(path, O_CREAT | O_TRUNC | O_WRONLY, 0644);
    if (fd < 0) {
        return 0;
    }
    int ok = write(fd, "1", 1) == 1;
    close(fd);
    return ok;
}

static int signal_wait_ready(const char *path) {
    for (int i = 0; i < 4000; i++) {
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            char c = 0;
            int n = read(fd, &c, 1);
            close(fd);
            if (n == 1) {
                return 1;
            }
        }
        usleep(1000);
    }
    return 0;
}

static int test_cross_signals(void) {
    static const char *const ready1 = "/sig-ready-1.txt";
    static const char *const ready2 = "/sig-ready-2.txt";
    static const char *const ready3 = "/sig-ready-3.txt";
    struct sigaction act;
    memset(&act, 0, sizeof(act));
    act.sa_handler = test_signal_handler;
    sigemptyset(&act.sa_mask);
    if (sigaction(SIGUSR1, &act, NULL) != 0) {
        return 0;
    }
    sigset_t usr1;
    sigemptyset(&usr1);
    sigaddset(&usr1, SIGUSR1);
    if (kill(getpid(), 0) != 0) {
        return 0;
    }
    unlink(ready1);
    unlink(ready2);
    unlink(ready3);

    g_test_signal_seen = 0;
    pid_t pid = fork();
    if (pid < 0) {
        return 0;
    }
    if (pid == 0) {
        sigset_t old;
        if (sigprocmask(SIG_BLOCK, &usr1, &old) != 0 ||
            !signal_mark_ready(ready1)) {
            _exit(9);
        }
        siginfo_t si;
        memset(&si, 0, sizeof(si));
        int sig = sigwaitinfo(&usr1, &si);
        if (sig != SIGUSR1 || si.si_signo != SIGUSR1 ||
            si.si_pid != getppid() || g_test_signal_seen != 0) {
            _exit(9);
        }
        _exit(7);
    }

    int ok = 1;
    int ready = signal_wait_ready(ready1);
    if (!ready || kill(pid, 0) != 0 || kill(pid, SIGUSR1) != 0) {
        ok = 0;
        if (!ready) {
            (void)kill(pid, SIGKILL);
        }
    }
    int status = 0;
    pid_t wp = waitpid(pid, &status, 0);
    if (wp != pid || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 7) {
        ok = 0;
    }
    errno = 0;
    if (kill(pid, 0) != -1 || errno != ESRCH) {
        ok = 0;
    }
    unlink(ready1);

    g_test_signal_seen = 0;
    pid = fork();
    if (pid < 0) {
        return 0;
    }
    if (pid == 0) {
        sigset_t old;
        if (sigprocmask(SIG_BLOCK, &usr1, &old) != 0 ||
            !signal_mark_ready(ready2)) {
            _exit(9);
        }
        sigset_t empty;
        sigemptyset(&empty);
        errno = 0;
        int rc = sigsuspend(&empty);
        if (rc != -1 || errno != EINTR || g_test_signal_seen != SIGUSR1) {
            _exit(9);
        }
        _exit(7);
    }
    ready = signal_wait_ready(ready2);
    if (!ready || kill(pid, SIGUSR1) != 0) {
        ok = 0;
        if (!ready) {
            (void)kill(pid, SIGKILL);
        }
    }
    status = 0;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 7) {
        ok = 0;
    }
    unlink(ready2);

    g_test_signal_seen = 0;
    pid = fork();
    if (pid < 0) {
        return 0;
    }
    if (pid == 0) {
        sigset_t old;
        if (sigprocmask(SIG_BLOCK, &usr1, &old) != 0) {
            _exit(9);
        }
        int sfd = signalfd(-1, &usr1, SFD_CLOEXEC);
        if (sfd < 0 || !signal_mark_ready(ready3)) {
            _exit(9);
        }
        struct signalfd_siginfo ssi;
        memset(&ssi, 0, sizeof(ssi));
        ssize_t n = read(sfd, &ssi, sizeof(ssi));
        int sigfd_ok =
            n == (ssize_t)sizeof(ssi) && ssi.ssi_signo == SIGUSR1 &&
            ssi.ssi_pid == (uint32_t)getppid() && g_test_signal_seen == 0;
        close(sfd);
        _exit(sigfd_ok ? 7 : 9);
    }
    ready = signal_wait_ready(ready3);
    if (!ready || kill(pid, SIGUSR1) != 0) {
        ok = 0;
        if (!ready) {
            (void)kill(pid, SIGKILL);
        }
    }
    status = 0;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 7) {
        ok = 0;
    }
    unlink(ready3);
    if (signal(SIGUSR1, SIG_DFL) == SIG_ERR) {
        ok = 0;
    }
    return ok;
}

static int test_fork_wait(void) {
    int fd = open("/fork-test.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 0;
    }
    if (write(fd, "parent", 6) != 6 || lseek(fd, 0, SEEK_SET) != 0) {
        close(fd);
        unlink("/fork-test.txt");
        return 0;
    }
    volatile int marker = 1;
    errno = 0;
    pid_t pid = fork();
    if (pid < 0) {
        int unsupported = (errno == ENOSYS || errno == ENOTSUP);
        close(fd);
        if (unsupported) {
            unlink("/fork-test.txt");
            return -1;
        }
        return 0;
    }
    if (pid == 0) {
        marker = 2;
        char ibuf[8];
        memset(ibuf, 0, sizeof(ibuf));
        int inherited_ok =
            read(fd, ibuf, 6) == 6 && memcmp(ibuf, "parent", 6) == 0 &&
            lseek(fd, 0, SEEK_END) == 6 && write(fd, "child", 5) == 5;
        close(fd);
        int cfd = open("/fork-test.txt", O_WRONLY);
        if (cfd >= 0) {
            close(cfd);
        }
        _exit(inherited_ok ? 7 : 9);
    }
    int status = 0;
    pid_t waited = waitpid(pid, &status, 0);
    int ok = waited == pid && WIFEXITED(status) &&
             WEXITSTATUS(status) == 7 && marker == 1;
    char ibuf[16];
    memset(ibuf, 0, sizeof(ibuf));
    if (lseek(fd, 0, SEEK_SET) != 0 || read(fd, ibuf, 11) != 11 ||
        memcmp(ibuf, "parentchild", 11) != 0) {
        ok = 0;
    }
    close(fd);
    unlink("/fork-test.txt");

    pid = fork();
    if (pid < 0) {
        return 0;
    }
    if (pid == 0) {
        for (;;) {
        }
    }
    if (kill(pid, SIGKILL) != 0) {
        ok = 0;
    }
    status = 0;
    waited = waitpid(pid, &status, 0);
    if (waited != pid || !WIFSIGNALED(status) ||
        WTERMSIG(status) != SIGKILL) {
        ok = 0;
    }

    int ofd = open("/fork-ofd.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (ofd < 0) {
        return 0;
    }
    if (write(ofd, "abcdef", 6) != 6 || lseek(ofd, 0, SEEK_SET) != 0) {
        close(ofd);
        unlink("/fork-ofd.txt");
        return 0;
    }
    pid = fork();
    if (pid < 0) {
        close(ofd);
        unlink("/fork-ofd.txt");
        return 0;
    }
    if (pid == 0) {
        char c = 0;
        int shared_ok = read(ofd, &c, 1) == 1 && c == 'a';
        close(ofd);
        _exit(shared_ok ? 7 : 9);
    }
    status = 0;
    waited = waitpid(pid, &status, 0);
    if (waited != pid || !WIFEXITED(status) ||
        WEXITSTATUS(status) != 7) {
        ok = 0;
    }
    char shared_c = 0;
    if (read(ofd, &shared_c, 1) != 1 || shared_c != 'b') {
        ok = 0;
    }
    close(ofd);
    unlink("/fork-ofd.txt");

    if (!test_cross_signals()) {
        ok = 0;
    }
    return ok;
}

static int test_splice_io(void) {
    int ok = 1;
    int in[2] = {-1, -1};
    int out[2] = {-1, -1};
    if (pipe(in) != 0 || pipe(out) != 0) {
        return 0;
    }
    if (write(in[1], "splice", 6) != 6) {
        ok = 0;
    }
    ssize_t n = splice(in[0], NULL, out[1], NULL, 6, 0);
    if (n != 6) {
        ok = 0;
    }
    char buf[32];
    memset(buf, 0, sizeof(buf));
    if (read(out[0], buf, 6) != 6 || memcmp(buf, "splice", 6) != 0) {
        ok = 0;
    }
    if (write(in[1], "teedata", 7) != 7) {
        ok = 0;
    }
    n = tee(in[0], out[1], 7, 0);
    if (n != 7) {
        ok = 0;
    }
    memset(buf, 0, sizeof(buf));
    if (read(in[0], buf, 7) != 7 || memcmp(buf, "teedata", 7) != 0) {
        ok = 0;
    }
    memset(buf, 0, sizeof(buf));
    if (read(out[0], buf, 7) != 7 || memcmp(buf, "teedata", 7) != 0) {
        ok = 0;
    }
    errno = 0;
    if (tee(in[0], out[1], 1, SPLICE_F_NONBLOCK) != -1 ||
        errno != EAGAIN) {
        ok = 0;
    }
    char first[] = "hello";
    char second[] = " world";
    struct iovec iov[2];
    iov[0].iov_base = first;
    iov[0].iov_len = 5;
    iov[1].iov_base = second;
    iov[1].iov_len = 6;
    n = vmsplice(in[1], iov, 2, 0);
    if (n != 11) {
        ok = 0;
    }
    memset(buf, 0, sizeof(buf));
    if (read(in[0], buf, 11) != 11 ||
        memcmp(buf, "hello world", 11) != 0) {
        ok = 0;
    }
    int fd = open("/splice.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        ok = 0;
    } else {
        if (write(fd, "abcdef", 6) != 6) {
            ok = 0;
        }
        off_t off = 0;
        n = splice(fd, &off, out[1], NULL, 3, 0);
        if (n != 3 || off != 3) {
            ok = 0;
        }
        memset(buf, 0, sizeof(buf));
        if (read(out[0], buf, 3) != 3 || memcmp(buf, "abc", 3) != 0) {
            ok = 0;
        }
        n = splice(fd, &off, out[1], NULL, 3, 0);
        if (n != 3 || off != 6) {
            ok = 0;
        }
        memset(buf, 0, sizeof(buf));
        if (read(out[0], buf, 3) != 3 || memcmp(buf, "def", 3) != 0) {
            ok = 0;
        }
        close(fd);
        unlink("/splice.txt");
    }
    close(in[0]);
    close(in[1]);
    close(out[0]);
    close(out[1]);
    return ok;
}

static int test_fexecve_execveat(void) {
    int efd = open("/tmp/init.elf", O_RDONLY | O_CLOEXEC);
    if (efd < 0) {
        return 0;
    }
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) {
        close(efd);
        return 0;
    }
    if (pid == 0) {
        char *argv[] = {"/tmp/init.elf", "--exec-child", NULL};
        char *envp[] = {"OA_EXEC_TEST=42", NULL};
        fexecve(efd, argv, envp);
        _exit(99);
    }
    close(efd);
    int status = 0;
    pid_t waited = waitpid(pid, &status, 0);
    if (!(waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0)) {
        return 0;
    }
    int dfd = open("/tmp", O_RDONLY);
    if (dfd < 0) {
        return 0;
    }
    pid = fork();
    if (pid < 0) {
        close(dfd);
        return 0;
    }
    if (pid == 0) {
        char *argv[] = {"/tmp/init.elf", "--exec-child", NULL};
        char *envp[] = {"OA_EXEC_TEST=42", NULL};
        syscall(SYS_execveat, dfd, "init.elf", argv, envp, 0);
        _exit(99);
    }
    close(dfd);
    status = 0;
    waited = waitpid(pid, &status, 0);
    return waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

static int test_exec_fd_inherit(void) {
    unlink("/exec-keep.txt");
    unlink("/exec-close.txt");
    int keep = open("/exec-keep.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (keep < 0) {
        return 0;
    }
    if (write(keep, "keepfd", 6) != 6 || lseek(keep, 0, SEEK_SET) != 0) {
        close(keep);
        unlink("/exec-keep.txt");
        return 0;
    }
    int clo = open("/exec-close.txt",
                   O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0644);
    if (clo < 0) {
        close(keep);
        unlink("/exec-keep.txt");
        return 0;
    }
    char keep_s[16];
    char clo_s[16];
    snprintf(keep_s, sizeof(keep_s), "%d", keep);
    snprintf(clo_s, sizeof(clo_s), "%d", clo);
    pid_t pid = fork();
    if (pid < 0) {
        close(keep);
        close(clo);
        unlink("/exec-keep.txt");
        unlink("/exec-close.txt");
        return 0;
    }
    if (pid == 0) {
        if (chdir("/tmp") != 0) {
            _exit(99);
        }
        char *argv[] = {"/tmp/init.elf", "--exec-fd-child", keep_s, clo_s,
                        NULL};
        char *envp[] = {"OA_EXEC_TEST=42", NULL};
        execve("/tmp/init.elf", argv, envp);
        _exit(99);
    }
    int status = 0;
    pid_t waited = waitpid(pid, &status, 0);
    int ok = waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    if (lseek(keep, 0, SEEK_CUR) != 6) {
        ok = 0;
    }
    close(keep);
    close(clo);
    unlink("/exec-keep.txt");
    unlink("/exec-close.txt");
    return ok;
}

static int test_execve(void) {
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) {
        int unsupported = (errno == ENOSYS || errno == ENOTSUP);
        return unsupported ? -1 : 0;
    }
    if (pid == 0) {
        char *argv[] = {"/tmp/init.elf", "--exec-child", NULL};
        char *envp[] = {"OA_EXEC_TEST=42", NULL};
        execve("/tmp/init.elf", argv, envp);
        int unsupported = (errno == ENOSYS || errno == ENOTSUP);
        _exit(unsupported ? 98 : 99);
    }
    int status = 0;
    pid_t waited = waitpid(pid, &status, 0);
    if (waited == pid && WIFEXITED(status) && WEXITSTATUS(status) == 98) {
        return -1;
    }
    if (!(waited == pid && WIFEXITED(status) &&
          WEXITSTATUS(status) == 0)) {
        return 0;
    }
    if (!test_fexecve_execveat()) {
        return 0;
    }
    return test_exec_fd_inherit();
}

static int test_float_stdio(void) {
    char buf[64];
    memset(buf, 0, sizeof(buf));
    int n = snprintf(buf, sizeof(buf), "%.2f %g", 3.14159, 0.5);
    if (n < 0 || strcmp(buf, "3.14 0.5") != 0) {
        return 0;
    }
    memset(buf, 0, sizeof(buf));
    n = snprintf(buf, sizeof(buf), "%8.1f", -2.5);
    if (n < 0 || strcmp(buf, "    -2.5") != 0) {
        return 0;
    }
    double d = 0.0;
    float f = 0.0f;
    if (sscanf("3.25 -1.5e2", "%lf %f", &d, &f) != 2) {
        return 0;
    }
    if (d < 3.249 || d > 3.251 || f < -150.1f || f > -149.9f) {
        return 0;
    }
    return 1;
}

static int test_poll_select(void) {
    int fds[2] = {-1, -1};
    if (pipe(fds) != 0) {
        return 0;
    }
    int ok = 1;
    struct pollfd pfd;
    pfd.fd = fds[0];
    pfd.events = POLLIN;
    pfd.revents = 0;
    if (poll(&pfd, 1, 0) != 0 || pfd.revents != 0) {
        ok = 0;
    }
    if (write(fds[1], "abc", 3) != 3) {
        ok = 0;
    }
    pfd.revents = 0;
    if (poll(&pfd, 1, 10) != 1 || !(pfd.revents & POLLIN)) {
        ok = 0;
    }
    struct pollfd wpfd;
    wpfd.fd = fds[1];
    wpfd.events = POLLOUT;
    wpfd.revents = 0;
    if (poll(&wpfd, 1, 0) != 1 || !(wpfd.revents & POLLOUT)) {
        ok = 0;
    }
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fds[0], &rfds);
    struct timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 10000;
    if (select(fds[0] + 1, &rfds, NULL, NULL, &tv) != 1 ||
        !FD_ISSET(fds[0], &rfds)) {
        ok = 0;
    }
    char buf[8];
    if (read(fds[0], buf, 3) != 3 || memcmp(buf, "abc", 3) != 0) {
        ok = 0;
    }
    int ep = epoll_create1(0);
    if (ep >= 0) {
        struct epoll_event ev;
        memset(&ev, 0, sizeof(ev));
        ev.events = EPOLLIN;
        ev.data.u32 = 0x1234;
        if (epoll_ctl(ep, EPOLL_CTL_ADD, fds[0], &ev) != 0) {
            ok = 0;
        }
        if (write(fds[1], "z", 1) != 1) {
            ok = 0;
        }
        struct epoll_event out;
        memset(&out, 0, sizeof(out));
        if (epoll_wait(ep, &out, 1, 10) != 1 ||
            !(out.events & EPOLLIN) || out.data.u32 != 0x1234) {
            ok = 0;
        }
        if (epoll_ctl(ep, EPOLL_CTL_DEL, fds[0], NULL) != 0) {
            ok = 0;
        }
    } else {
        ok = 0;
    }
    close(fds[1]);
    pfd.revents = 0;
    if (poll(&pfd, 1, 10) != 1 ||
        !(pfd.revents & (POLLIN | POLLHUP))) {
        ok = 0;
    }
    close(fds[0]);
    return ok;
}

static int test_links(void) {
    int ok = 1;
    int fd = open("/sym-target.txt", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        return 0;
    }
    if (write(fd, "sym-content", 11) != 11 || close(fd) != 0) {
        ok = 0;
    }
    if (symlink("/sym-target.txt", "/sym-link") != 0) {
        ok = 0;
    }
    char target[64];
    memset(target, 0, sizeof(target));
    ssize_t n = readlink("/sym-link", target, sizeof(target) - 1);
    if (n != 15 || memcmp(target, "/sym-target.txt", 15) != 0) {
        ok = 0;
    }
    struct stat st;
    memset(&st, 0, sizeof(st));
    if (lstat("/sym-link", &st) != 0 || !S_ISLNK(st.st_mode)) {
        ok = 0;
    }
    memset(&st, 0, sizeof(st));
    if (stat("/sym-link", &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size != 11) {
        ok = 0;
    }
    fd = open("/sym-link", O_RDONLY);
    if (fd >= 0) {
        char buf[16];
        memset(buf, 0, sizeof(buf));
        if (read(fd, buf, 11) != 11 || memcmp(buf, "sym-content", 11) != 0) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    unlink("/sym-link");

    fd = open("/hl-old", O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd < 0) {
        ok = 0;
    } else {
        if (write(fd, "link-data", 9) != 9 || close(fd) != 0) {
            ok = 0;
        }
    }
    if (link("/hl-old", "/hl-new") != 0) {
        ok = 0;
    }
    fd = open("/hl-new", O_WRONLY | O_TRUNC);
    if (fd >= 0) {
        if (write(fd, "updated!!", 9) != 9) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    fd = open("/hl-old", O_RDONLY);
    if (fd >= 0) {
        char buf[16];
        memset(buf, 0, sizeof(buf));
        if (read(fd, buf, 9) != 9 || memcmp(buf, "updated!!", 9) != 0) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    if (unlink("/hl-old") != 0) {
        ok = 0;
    }
    fd = open("/hl-new", O_RDONLY);
    if (fd >= 0) {
        char buf[16];
        memset(buf, 0, sizeof(buf));
        if (read(fd, buf, 9) != 9 || memcmp(buf, "updated!!", 9) != 0) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    unlink("/hl-new");

    const char *dir = "/long-directory-name-123456";
    if (mkdir(dir, 0755) != 0) {
        ok = 0;
    }
    const char *oldp = "/long-directory-name-123456/old-file.txt";
    const char *newp = "/long-directory-name-123456/new-file.txt";
    fd = open(oldp, O_CREAT | O_TRUNC | O_RDWR, 0644);
    if (fd >= 0) {
        if (write(fd, "long-path", 9) != 9) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    if (rename(oldp, newp) != 0) {
        ok = 0;
    }
    if (open(oldp, O_RDONLY) >= 0) {
        ok = 0;
    }
    fd = open(newp, O_RDONLY);
    if (fd >= 0) {
        char buf[16];
        memset(buf, 0, sizeof(buf));
        if (read(fd, buf, 9) != 9 || memcmp(buf, "long-path", 9) != 0) {
            ok = 0;
        }
        close(fd);
    } else {
        ok = 0;
    }
    unlink(newp);
    rmdir(dir);
    unlink("/sym-target.txt");
    return ok;
}

static int test_wchar_locale(void) {
    if (!setlocale(LC_ALL, "C.UTF-8")) {
        return 0;
    }
    wchar_t wstr[16];
    if (!wcscpy(wstr, L"wide-\u5BBD")) {
        return 0;
    }
    if (wcslen(wstr) != 6 || wcscmp(wstr, L"wide-\u5BBD") != 0 ||
        wcschr(wstr, L'-') != &wstr[4]) {
        return 0;
    }
    char mb[8];
    size_t n = wcrtomb(mb, (wchar_t)0x5BBD, NULL);
    if (n != 3) {
        return 0;
    }
    wchar_t round = 0;
    if (mbrtowc(&round, mb, n, NULL) != 3 || round != (wchar_t)0x5BBD) {
        return 0;
    }
    wchar_t copy[8];
    wmemcpy(copy, wstr, 6);
    if (wmemcmp(copy, wstr, 6) != 0 || wcsrchr(wstr, L'\u5BBD') != &wstr[5]) {
        return 0;
    }
    if (!setlocale(LC_ALL, "C")) {
        return 0;
    }
    struct lconv *lc = localeconv();
    if (!lc || lc->decimal_point[0] != '.') {
        return 0;
    }
    return 1;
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
    char *big2 = realloc(big, 256 * 1024);
    if (!big2) {
        free(big);
        return 0;
    }
    if (big2[0] != 11 || big2[128 * 1024 - 1] != 22) {
        ok = 0;
    }
    big2[64 * 1024 - 1] = 44;
    big2[256 * 1024 - 1] = 33;
    if (big2[64 * 1024 - 1] != 44 ||
        big2[256 * 1024 - 1] != 33) {
        ok = 0;
    }
    char *big3 = realloc(big2, 64 * 1024);
    if (!big3) {
        free(big2);
        return 0;
    }
    if (big3[0] != 11 || big3[64 * 1024 - 1] != 44) {
        ok = 0;
    }
    free(big3);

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

static int time_fail(int line) {
    printf("[musl-posix-test] time check failed at line %d\n", line);
    return 0;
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
    if (timespec_ms(&t2) < timespec_ms(&t1) + 200) {
        return time_fail(__LINE__);
    }

    /* Exercise the full musl struct tm layout and mktime/localtime_r path
     * that QuickJS uses in the NSH desktop.  Canaries catch callers that
     * allocate the smaller newlib struct tm while linking musl time code. */
    if (setenv("TZ", "UTC0", 1) != 0) {
        return time_fail(__LINE__);
    }
    tzset();
    time_t epoch = 0;
    struct tm tm;
    memset(&tm, 0xa5, sizeof(tm));
    if (!localtime_r(&epoch, &tm) || tm.tm_year != 70 || tm.tm_mon != 0 ||
        tm.tm_mday != 1 || tm.tm_hour != 0 || tm.tm_min != 0 ||
        tm.tm_sec != 0 || tm.tm_wday != 4 || tm.tm_yday != 0 ||
        tm.tm_isdst != 0 || tm.tm_gmtoff != 0 || !tm.tm_zone) {
        printf("localtime utc: year=%d mon=%d mday=%d h=%d m=%d s=%d "
               "wday=%d yday=%d isdst=%d off=%ld zone=%p\n",
               tm.tm_year, tm.tm_mon, tm.tm_mday, tm.tm_hour, tm.tm_min,
               tm.tm_sec, tm.tm_wday, tm.tm_yday, tm.tm_isdst,
               (long)tm.tm_gmtoff, (void *)tm.tm_zone);
        return time_fail(__LINE__);
    }

    struct {
        unsigned char pre[16];
        struct tm value;
        unsigned char post[16];
    } guarded;
    memset(&guarded, 0xa5, sizeof(guarded));
    guarded.value.tm_year = 2001 - 1900;
    guarded.value.tm_mon = 7 - 1;
    guarded.value.tm_mday = 4;
    guarded.value.tm_hour = 0;
    guarded.value.tm_min = 0;
    guarded.value.tm_sec = 1;
    guarded.value.tm_isdst = -1;
    if (mktime(&guarded.value) != 994204801 ||
        guarded.value.tm_gmtoff != 0 || !guarded.value.tm_zone) {
        printf("mktime utc: t=%ld off=%ld zone=%p\n",
               (long)mktime(&guarded.value), (long)guarded.value.tm_gmtoff,
               (void *)guarded.value.tm_zone);
        return time_fail(__LINE__);
    }
    for (size_t i = 0; i < sizeof(guarded.pre); i++) {
        if (guarded.pre[i] != 0xa5 || guarded.post[i] != 0xa5) {
            return time_fail(__LINE__);
        }
    }

    if (setenv("TZ", "EST5", 1) != 0) {
        return time_fail(__LINE__);
    }
    tzset();
    memset(&tm, 0xa5, sizeof(tm));
    if (!localtime_r(&epoch, &tm) || tm.tm_year != 69 || tm.tm_mon != 11 ||
        tm.tm_mday != 31 || tm.tm_hour != 19 || tm.tm_min != 0 ||
        tm.tm_sec != 0 || tm.tm_isdst != 0 || tm.tm_gmtoff != -18000 ||
        !tm.tm_zone) {
        printf("localtime est: year=%d mon=%d mday=%d h=%d m=%d s=%d "
               "wday=%d yday=%d isdst=%d off=%ld zone=%p\n",
               tm.tm_year, tm.tm_mon, tm.tm_mday, tm.tm_hour, tm.tm_min,
               tm.tm_sec, tm.tm_wday, tm.tm_yday, tm.tm_isdst,
               (long)tm.tm_gmtoff, (void *)tm.tm_zone);
        return time_fail(__LINE__);
    }
    struct tm local = {0};
    local.tm_year = 2001 - 1900;
    local.tm_mon = 7 - 1;
    local.tm_mday = 4;
    local.tm_hour = 0;
    local.tm_min = 0;
    local.tm_sec = 1;
    local.tm_isdst = -1;
    time_t local_result = mktime(&local);
    if (local_result != 994204801 + 5 * 3600 ||
        local.tm_gmtoff != -18000 || !local.tm_zone) {
        printf("mktime est: t=%ld off=%ld zone=%p\n", (long)local_result,
               (long)local.tm_gmtoff, (void *)local.tm_zone);
        return time_fail(__LINE__);
    }
    struct tm utc = {0};
    utc.tm_year = 2001 - 1900;
    utc.tm_mon = 7 - 1;
    utc.tm_mday = 4;
    utc.tm_hour = 0;
    utc.tm_min = 0;
    utc.tm_sec = 1;
    utc.tm_isdst = -1;
    time_t timegm_result = timegm(&utc);
    if (timegm_result != 994204801 || utc.tm_gmtoff != 0 ||
        !utc.tm_zone) {
        printf("timegm: t=%ld off=%ld zone=%p\n", (long)timegm_result,
               (long)utc.tm_gmtoff, (void *)utc.tm_zone);
        return time_fail(__LINE__);
    }
    time_t fixed = 994204801;
    struct tm g;
    memset(&g, 0xa5, sizeof(g));
    if (!gmtime_r(&fixed, &g) || g.tm_year != 101 || g.tm_mon != 6 ||
        g.tm_mday != 4 || g.tm_hour != 0 || g.tm_min != 0 ||
        g.tm_sec != 1 || g.tm_wday != 3 || g.tm_yday != 184 ||
        g.tm_gmtoff != 0) {
        printf("gmtime: year=%d mon=%d mday=%d h=%d m=%d s=%d wday=%d "
               "yday=%d off=%ld\n", g.tm_year, g.tm_mon, g.tm_mday,
               g.tm_hour, g.tm_min, g.tm_sec, g.tm_wday, g.tm_yday,
               (long)g.tm_gmtoff);
        return time_fail(__LINE__);
    }
    char text[32];
    if (!asctime_r(&g, text) ||
        strcmp(text, "Wed Jul  4 00:00:01 2001\n") != 0) {
        printf("asctime_r: '%s'\n", text);
        return time_fail(__LINE__);
    }
    if (difftime(10, 4) != 6.0) {
        return time_fail(__LINE__);
    }
    clock_t clk = clock();
    if (clk == (clock_t)-1) {
        printf("clock() returned -1\n");
        return time_fail(__LINE__);
    }
    (void)unsetenv("TZ");
    tzset();
    return 1;
}

int main(int argc, char **argv, char **envp) {
    if (argc >= 4 && argv && argv[1] &&
        strcmp(argv[1], "--exec-fd-child") == 0) {
        int keep = atoi(argv[2]);
        int clo = atoi(argv[3]);
        char buf[16];
        memset(buf, 0, sizeof(buf));
        int ok = read(keep, buf, 6) == 6 &&
                 memcmp(buf, "keepfd", 6) == 0;
        if (lseek(keep, 0, SEEK_CUR) != 6) {
            ok = 0;
        }
        struct stat st;
        memset(&st, 0, sizeof(st));
        if (fstat(keep, &st) != 0 || st.st_size != 6) {
            ok = 0;
        }
        errno = 0;
        char c = 0;
        if (read(clo, &c, 1) != -1 || errno != EBADF) {
            ok = 0;
        }
        char cwd[32];
        memset(cwd, 0, sizeof(cwd));
        if (getcwd(cwd, sizeof(cwd)) == NULL ||
            strcmp(cwd, "/tmp") != 0) {
            ok = 0;
        }
        return ok ? 0 : 1;
    }
    if (argc > 1 && argv && argv[1] &&
        strcmp(argv[1], "--exec-child") == 0) {
        int ok = argc == 2 && argv[2] == NULL;
        int found_env = 0;
        if (envp) {
            for (int i = 0; envp[i]; i++) {
                if (strcmp(envp[i], "OA_EXEC_TEST=42") == 0) {
                    found_env = 1;
                    break;
                }
            }
        }
        const char *ge = getenv("OA_EXEC_TEST");
        if (!found_env || !ge || strcmp(ge, "42") != 0) {
            ok = 0;
        }
        printf("[musl-posix-test] execve-child %s\n", ok ? "ok" : "fail");
        return ok ? 0 : 1;
    }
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

    int process_ok = getpid() > 0 && gettid() > 0 && getppid() >= 0 &&
                     getppid() != getpid();
    printf("[musl-posix-test] process %s\n", process_ok ? "ok" : "fail");

    int env_ok = test_env();
    printf("[musl-posix-test] env %s\n", env_ok ? "ok" : "fail");

    int misc_ok = test_misc();
    printf("[musl-posix-test] misc %s\n", misc_ok ? "ok" : "fail");

    int anonfd_ok = test_anonfd();
    printf("[musl-posix-test] anonfd %s\n", anonfd_ok ? "ok" : "fail");

    int ipc_ok = test_ipc();
    printf("[musl-posix-test] ipc %s\n", ipc_ok ? "ok" : "fail");

    int pipe_ok = test_pipe();
    printf("[musl-posix-test] pipe %s\n", pipe_ok ? "ok" : "fail");

    int splice_ok = test_splice_io();
    printf("[musl-posix-test] splice %s\n", splice_ok ? "ok" : "fail");

    int wchar_ok = test_wchar_locale();
    printf("[musl-posix-test] wchar %s\n", wchar_ok ? "ok" : "fail");

    int smap_ok = test_shared_mmap();
    printf("[musl-posix-test] shared-mmap %s\n", smap_ok ? "ok" : "fail");

    int links_ok = test_links();
    printf("[musl-posix-test] links %s\n", links_ok ? "ok" : "fail");

    int poll_ok = test_poll_select();
    printf("[musl-posix-test] poll %s\n", poll_ok ? "ok" : "fail");

    int float_ok = test_float_stdio();
    printf("[musl-posix-test] float %s\n", float_ok ? "ok" : "fail");

    int fork_ok = test_fork_wait();
    if (fork_ok < 0) {
        printf("[musl-posix-test] fork skipped\n");
    } else {
        printf("[musl-posix-test] fork %s\n", fork_ok ? "ok" : "fail");
    }

    int exec_ok = test_execve();
    if (exec_ok < 0) {
        printf("[musl-posix-test] execve skipped\n");
    } else {
        printf("[musl-posix-test] execve %s\n", exec_ok ? "ok" : "fail");
    }

    int signal_ok = test_signals();
    printf("[musl-posix-test] signals %s\n", signal_ok ? "ok" : "fail");

    musl_run_ltp_posix_time_tests();
    musl_run_pthread_tests();

    (void)atexit(atexit_report);
    printf("[musl-posix-test] done\n");
    exit(0);
}
