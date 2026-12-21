/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_LIBUSER_H
#define OA_LIBUSER_H

#define OA_SYS_WRITE 1
#define OA_SYS_OPEN 3
#define OA_SYS_READ 4
#define OA_SYS_CLOSE 5
#define OA_SYS_TICKS 6
#define OA_SYS_WAIT 7
#define OA_SYS_LSEEK 8
#define OA_SYS_MMAP 9
#define OA_SYS_UNLINK 10
#define OA_SYS_MKDIR 11
#define OA_SYS_STAT 12
#define OA_SYS_GETDENTS 13
#define OA_SYS_RMDIR 14
#define OA_SYS_CHDIR 15
#define OA_SYS_GETCWD 16
#define OA_SYS_GETCPU 57
#define OA_SYS_SETAFFINITY 58
#define OA_SYS_GETPID 39
#define OA_SYS_SPAWN 40
#define OA_SYS_EXECVE 41
#define OA_SYS_PIPE 42
#define OA_SYS_FORK 43
#define OA_SYS_MUNMAP 44
#define OA_SYS_KILL 45
#define OA_SYS_DUP 46
#define OA_SYS_DUP2 47
#define OA_SYS_WAIT_NOHANG 48
#define OA_SYS_SIGACTION 49
#define OA_SYS_SIGRETURN 50
#define OA_SYS_SIGPROCMASK 51
#define OA_SYS_MPROTECT 52
#define OA_SYS_MSYNC 53
#define OA_SYS_FSTAT 54
#define OA_SYS_POWEROFF 55
#define OA_SYS_PS 56
#define OA_SYS_EXIT 60

/* Monolithic thread/TLS/futex extension (see mono.syscall.v1). */
#define OA_SYS_GETTID 61
#define OA_SYS_EXIT_GROUP 62
#define OA_SYS_SET_TLS 63
#define OA_SYS_GET_TLS 64
#define OA_SYS_CLONE 65
#define OA_SYS_FUTEX 66
#define OA_SYS_BRK 67
#define OA_SYS_FTRUNCATE 68
#define OA_SYS_RENAME 69

#define OA_MAP_SHARED 1

#define OA_PROT_READ 1
#define OA_PROT_WRITE 2
#define OA_PROT_EXEC 4

#define OA_CLONE_DETACHED 1
#define OA_FUTEX_WAIT 0
#define OA_FUTEX_WAKE 1
#define OA_FUTEX_WAIT_TIMEOUT 2

#define OA_SIG_DFL 0
#define OA_SIG_IGN 1
#define OA_SIGUSR1 10
#define OA_SIG_BLOCK 0
#define OA_SIG_UNBLOCK 1
#define OA_SIG_SETMASK 2

#define OA_O_RDONLY 0
#define OA_O_WRONLY 1
#define OA_O_RDWR 2
#define OA_O_CREAT 64
#define OA_O_TRUNC 512

typedef struct {
    int type;
    unsigned long size;
} oa_stat_t;

typedef struct {
    int type;
    char name[32];
} oa_dirent_t;

typedef void (*oa_sighandler_t)(int);

long oa_syscall(long nr, long arg);
long oa_syscall3(long nr, long a0, long a1, long a2);
long oa_syscall6(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
unsigned long oa_strlen(const char *s);
int oa_str_eq(const char *a, const char *b);
long oa_open(const char *path, int flags, int mode);
long oa_close(int fd);
long oa_lseek(int fd, long offset, int whence);
long oa_stat(const char *path, oa_stat_t *st);
long oa_mkdir(const char *path);
long oa_unlink(const char *path);
long oa_rmdir(const char *path);
long oa_getdents(int fd, oa_dirent_t *out);
long oa_chdir(const char *path);
long oa_getcwd(char *buf, unsigned long len);
long oa_write(int fd, const void *buf, unsigned long len);
long oa_clock_ms(void);
long oa_read(int fd, void *buf, unsigned long len);
long oa_pipe(int fds[2]);
int oa_pipe_is_fd(int fd);
long oa_pipe_read(int fd, void *buf, unsigned long len);
long oa_pipe_write(int fd, const void *buf, unsigned long len);
long oa_pipe_close(int fd);
long oa_fork(void);
long oa_mmap(unsigned long len);
long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot);
long oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot);
long oa_munmap(void *addr, unsigned long len);
long oa_kill(long pid, long sig);
long oa_dup(int fd);
long oa_dup2(int oldfd, int newfd);
long oa_wait_nohang(long pid);
long oa_signal(int sig, oa_sighandler_t handler);
long oa_sigprocmask(int how, unsigned int mask);
long oa_mprotect(void *addr, unsigned long len, int prot);
long oa_msync(void *addr, unsigned long len);
long oa_fstat(int fd, oa_stat_t *st);
long oa_ftruncate(int fd, unsigned long len);
long oa_rename(const char *oldpath, const char *newpath);
long oa_getpid(void);
long oa_gettid(void);
long oa_exit(int code);
long oa_exit_group(int code);
long oa_set_tls(unsigned long tls);
unsigned long oa_get_tls(void);
long oa_clone(int flags, void (*entry)(void *), void *arg,
              void *stack_top, unsigned long tls);
long oa_futex_wait(void *uaddr, unsigned int value);
long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms);
long oa_futex_wake(void *uaddr, int count);
long oa_brk(unsigned long addr);
long oa_sleep_ms(unsigned long ms);
long oa_getcpu(void);
long oa_setaffinity(int pid, int cpu);
long oa_ps(char *buf, unsigned long len);
long oa_poweroff(void);
void oa_puts(const char *s);
void oa_put_num(long value);
int oa_snprintf(char *buf, unsigned long size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
long oa_read_line(char *buf, int max);
int oa_split_line(char *line, char **argv, int max);
void oa_make_path(char *out, unsigned long size, const char *name);

#endif
