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
#define OA_SYS_WAIT_PID 74
#define OA_SYS_SYMLINK 70
#define OA_SYS_LINK 71
#define OA_SYS_READLINK 72
#define OA_SYS_LSTAT 73
#define OA_SYS_CHMOD 75
#define OA_SYS_FCHMOD 76
#define OA_SYS_CHOWN 77
#define OA_SYS_LCHOWN 78
#define OA_SYS_FCHOWN 79
#define OA_SYS_GETPPID 80
#define OA_SYS_FSYNC 81
#define OA_SYS_SIGNAL_TAKE 82
#define OA_SYS_EXEC_TAKE 83
#define OA_SYS_NET_OPEN 84
#define OA_SYS_NET_CLOSE 85
#define OA_SYS_NET_MAC 86
#define OA_SYS_NET_LINK 87
#define OA_SYS_NET_INFO 88
#define OA_SYS_NET_READ 89
#define OA_SYS_NET_WRITE 90
#define OA_SYS_NET_STATS 91
#define OA_SYS_CLOCK_OFFSET 92
#define OA_SYS_CLOCK_ADJUST 93
#define OA_SYS_SETPGID 94
#define OA_SYS_GETPGID 95
#define OA_SYS_SETSID 96
#define OA_SYS_GETSID 97
#define OA_SYS_SIGMASK 98
#define OA_SYS_TIMER_CREATE 99
#define OA_SYS_TIMER_SETTIME 100
#define OA_SYS_TIMER_GETTIME 101
#define OA_SYS_TIMER_GETOVERRUN 102
#define OA_SYS_TIMER_DELETE 103
#define OA_SYS_THREAD_INTERRUPT 104
#define OA_SYS_TKILL 105
#define OA_SYS_SIG_TRAMPOLINE 107
#define OA_SYS_SIGQUEUE 108
#define OA_SYS_SIGNAL_TAKE_INFO 109
#define OA_SYS_SET_EUID 110
#define OA_SYS_SET_PRIORITY 111
#define OA_SYS_SET_NOCLDWAIT 112
#define OA_SYS_YIELD 113

#define OA_MAP_SHARED 1
#define OA_MAP_PRIVATE 2
#define OA_MAP_ANONYMOUS 0x20

#define OA_PROT_READ 1
#define OA_PROT_WRITE 2
#define OA_PROT_EXEC 4

#define OA_POLLIN 0x001
#define OA_POLLPRI 0x002
#define OA_POLLOUT 0x004
#define OA_POLLERR 0x008
#define OA_POLLHUP 0x010
#define OA_POLLNVAL 0x020

#define OA_EPOLLIN 0x001
#define OA_EPOLLPRI 0x002
#define OA_EPOLLOUT 0x004
#define OA_EPOLLERR 0x008
#define OA_EPOLLHUP 0x010
#define OA_EPOLLRDHUP 0x2000
#define OA_EPOLL_CTL_ADD 1
#define OA_EPOLL_CTL_DEL 2
#define OA_EPOLL_CTL_MOD 3

#define OA_CLONE_DETACHED 1
#define OA_FUTEX_WAIT 0
#define OA_FUTEX_WAKE 1
#define OA_FUTEX_WAIT_TIMEOUT 2
#define OA_FUTEX_PRIVATE 0x100
#define OA_FUTEX_CANCELED (-125)

#define OA_SIG_DFL 0
#define OA_SIG_IGN 1
#define OA_SIGUSR1 10
#define OA_SIG_BLOCK 0
#define OA_SIG_UNBLOCK 1
#define OA_SIG_SETMASK 2

#define OA_SIGMAX 65
#define OA_SA_NOCLDSTOP 0x00000001
#define OA_SA_NOCLDWAIT 0x00000002
#define OA_SA_SIGINFO 4
#define OA_SA_ONSTACK 0x08000000
#define OA_SA_NODEFER 0x40000000
#define OA_SA_RESETHAND 0x80000000
#define OA_SA_RESTART 0x10000000

#define OA_O_RDONLY 0
#define OA_O_WRONLY 1
#define OA_O_RDWR 2
#define OA_O_CREAT 64
#define OA_O_TRUNC 512

typedef struct {
    int type;
    unsigned long size;
    unsigned int mode;
    unsigned int uid;
    unsigned int gid;
    unsigned long ino;
    unsigned long atime;
    unsigned long mtime;
    unsigned long ctime;
} oa_stat_t;

/* Must stay layout-compatible with oa_vfs_dirent_t (vfs.h). */
typedef struct {
    int type;
    char name[256];
} oa_dirent_t;

typedef struct {
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
} oa_utsname_t;

typedef struct {
    int fd;
    unsigned int events;
    unsigned int revents;
} oa_pollfd_t;

typedef struct {
    unsigned int events;
    unsigned long long data;
} oa_epoll_event_t;

typedef void (*oa_sighandler_t)(int);

/* Layout-compatible with musl siginfo_t for the common SI_USER fields. */
typedef struct {
    int signo;
    int err;
    int code;
    int reserved0;
    int pid;
    unsigned int uid;
    union {
        int val_int;
        void *val_ptr;
    } value;
    unsigned char reserved[96];
} oa_siginfo_t;

typedef struct {
    oa_sighandler_t handler;
    void (*sigaction_fn)(int, oa_siginfo_t *, void *);
    unsigned long mask;
    int flags;
} oa_sigaction_t;

#define OA_SS_ONSTACK 1
#define OA_SS_DISABLE 2

typedef struct {
    void *ss_sp;
    int ss_flags;
    unsigned long ss_size;
} oa_stack_t;

long oa_syscall(long nr, long arg);
long oa_syscall3(long nr, long a0, long a1, long a2);
long oa_syscall6(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
unsigned long oa_strlen(const char *s);
int oa_str_eq(const char *a, const char *b);
long oa_open(const char *path, int flags, int mode);
long oa_close(int fd);
long oa_ioctl(int fd, unsigned long request, void *arg);
long oa_lseek(int fd, long offset, int whence);

/* User-space device descriptors (e.g. DRM render nodes).  A registered
 * path-prefix handler opens an opaque context; libuser owns the virtual fd
 * and routes ioctl/mmap/munmap/close through the provider without touching
 * the native VFS or kernel. */
typedef struct oa_fd_device_ops {
    int (*open)(const char *path, int flags, void **handle);
    void (*close)(void *handle);
    long (*ioctl)(void *handle, unsigned long request, void *arg);
    long (*mmap)(void *handle, unsigned long len, int prot, int flags,
                 long long off);
    long (*munmap)(void *handle, void *addr, unsigned long len);
} oa_fd_device_ops_t;

int oa_fd_device_register(const char *path_prefix,
                          const oa_fd_device_ops_t *ops);
void *oa_fd_device_handle(int fd, const oa_fd_device_ops_t *ops);
long oa_stat(const char *path, oa_stat_t *st);
long oa_mkdir(const char *path);
long oa_unlink(const char *path);
long oa_rmdir(const char *path);
long oa_getdents(int fd, oa_dirent_t *out);
long oa_chdir(const char *path);
long oa_getcwd(char *buf, unsigned long len);
long oa_write(int fd, const void *buf, unsigned long len);
/* Synchronous write variant: waits until console/file output is accepted.
 * Backends where oa_write is already synchronous use the same path. */
long oa_write_sync(int fd, const void *buf, unsigned long len);
long oa_clock_ms(void);
long long oa_clock_ms_for(int clockid);
void oa_clock_adjust_realtime_ms(long long delta_ms);
long long oa_clock_offset_get(void);
void oa_clock_offset_add(long long delta_ms);
long oa_mmap_native(void *addr, unsigned long len, int prot, int flags,
                    int fd, long long off);
long oa_eventfd2(unsigned int initval, int flags);
long oa_timerfd_create(int clockid, int flags);
typedef struct {
    long long tv_sec;
    long long tv_nsec;
} oa_timespec_t;
typedef struct {
    oa_timespec_t it_interval;
    oa_timespec_t it_value;
} oa_itimerspec_t;
typedef struct {
    long mq_flags;
    long mq_maxmsg;
    long mq_msgsize;
    long mq_curmsgs;
    long __unused[4];
} oa_mq_attr_t;
typedef struct {
    int notify;
    int signo;
    int tid;
} oa_mq_notify_t;
long oa_timerfd_settime(int fd, int flags, const oa_itimerspec_t *newv,
                        oa_itimerspec_t *oldv);
long oa_timerfd_gettime(int fd, oa_itimerspec_t *cur);
long oa_pidfd_open(int pid, int flags);
long oa_pidfd_pid(int fd);
long oa_pidfd_send_signal(int pidfd, int sig, int flags);
long oa_pidfd_getfd(int pidfd, int targetfd, int flags);
void oa_fd_poll_update(void);
long oa_dup(int fd);
void oa_fd_set_nonblock(int fd, int on);
long oa_read(int fd, void *buf, unsigned long len);
long oa_pipe(int fds[2]);
long oa_tee(int src_fd, int dst_fd, unsigned long len, int nonblock);
long oa_socket(int domain, int type, int protocol);
long oa_socketpair(int domain, int type, int protocol, int fds[2]);
long oa_socket_getsockopt(int fd, int level, int optname, void *optval,
                          unsigned int *optlen);
long oa_socket_setsockopt(int fd, int level, int optname,
                          const void *optval, unsigned int optlen);
long oa_socket_shutdown(int fd, int how);
long oa_socket_connect(int fd, const void *addr, int addrlen);
long oa_socket_bind(int fd, const void *addr, int addrlen);
long oa_socket_listen(int fd, int backlog);
long oa_socket_accept(int fd, void *addr, unsigned int *addrlen, int flags);
long oa_socket_getsockname(int fd, void *addr, unsigned int *addrlen);
long oa_socket_getpeername(int fd, void *addr, unsigned int *addrlen);
long oa_socket_sendto(int fd, const void *buf, unsigned long len,
                      int flags, const void *addr, int addrlen);
long oa_socket_recvfrom(int fd, void *buf, unsigned long len,
                        int flags, void *addr, unsigned int *addrlen);

typedef struct oa_net_socket_provider {
    long (*open)(int domain, int type, int protocol);
    long (*sendto)(int fd, const void *buf, unsigned long len, int flags,
                   const void *addr, int addrlen);
    long (*recvfrom)(int fd, void *buf, unsigned long len, int flags,
                     void *addr, unsigned int *addrlen);
    long (*getsockopt)(int fd, int level, int optname, void *optval,
                       unsigned int *optlen);
    long (*setsockopt)(int fd, int level, int optname,
                       const void *optval, unsigned int optlen);
    long (*shutdown)(int fd, int how);
    long (*connect)(int fd, const void *addr, int addrlen);
    long (*bind)(int fd, const void *addr, int addrlen);
    long (*listen)(int fd, int backlog);
    long (*accept)(int fd, void *addr, unsigned int *addrlen, int flags);
    long (*getsockname)(int fd, void *addr, unsigned int *addrlen);
    long (*getpeername)(int fd, void *addr, unsigned int *addrlen);
} oa_net_socket_provider_t;

extern const oa_net_socket_provider_t *oa_net_socket_provider
    __attribute__((__weak__));
long oa_mq_open(const char *name, int flags, int mode,
                const oa_mq_attr_t *attr);
long oa_mq_unlink(const char *name);
long oa_mq_timedsend(int fd, const void *msg, unsigned long len,
                     unsigned int prio, const oa_timespec_t *abs_timeout);
long oa_mq_timedreceive(int fd, void *msg, unsigned long len,
                        unsigned int *prio, const oa_timespec_t *abs_timeout);
long oa_mq_getattr(int fd, oa_mq_attr_t *attr);
long oa_mq_setattr(int fd, const oa_mq_attr_t *newattr,
                   oa_mq_attr_t *oldattr);
long oa_mq_notify(int fd, const oa_mq_notify_t *sev);
int oa_fd_poll(int fd);
long oa_poll(oa_pollfd_t *fds, unsigned long nfds, long timeout_ms);
long oa_epoll_create1(int flags);
long oa_epoll_ctl(int epfd, int op, int fd, const oa_epoll_event_t *event);
long oa_epoll_wait(int epfd, oa_epoll_event_t *events, int maxevents,
                   long timeout_ms);
long oa_fork(void);
long oa_execve(const char *path, char *const argv[],
               char *const envp[]);
long oa_mmap(unsigned long len);
long oa_mmap_file(int fd, unsigned long len, unsigned long off, int prot);
long oa_mmap_shared(int fd, unsigned long len, unsigned long off, int prot);
long oa_mmap_ex(void *addr, unsigned long len, int prot, int flags,
                int fd, long long off);
long oa_munmap_ex(void *addr, unsigned long len);
long oa_mprotect_ex(void *addr, unsigned long len, int prot);
long oa_msync_ex(void *addr, unsigned long len, int flags);
long oa_munmap(void *addr, unsigned long len);
long oa_kill(long pid, long sig);
long oa_setpgid(long pid, long pgid);
long oa_getpgid(long pid);
long oa_setsid(void);
long oa_getsid(long pid);
long oa_dup2(int oldfd, int newfd);
long oa_wait_nohang(long pid);
long oa_waitpid(long pid, int *status, int nohang);
long oa_wait_raw(long pid, int *raw, int nohang);
long oa_signal(int sig, oa_sighandler_t handler);
long oa_sigaction(int sig, const oa_sigaction_t *act, oa_sigaction_t *old);
long oa_sigaltstack(const oa_stack_t *ss, oa_stack_t *old);
long oa_sigprocmask(int how, unsigned int mask);
long oa_sigprocmask_mask(int how, unsigned long mask, unsigned long *old);
long oa_sigpending_mask(unsigned long *pending);
long oa_sigtimedwait_mask(unsigned long mask, oa_siginfo_t *info,
                          long timeout_ms);
long oa_signalfd(int fd, unsigned long mask, int flags);
long oa_raise(int sig);
long oa_sigsuspend_mask(unsigned long mask);
long oa_kill_remote(long pid, long sig);
long oa_sig_remote_take(unsigned long mask, int *sender);
long oa_sig_remote_take_info(unsigned long mask, oa_siginfo_t *info)
    __attribute__((__weak__));
long oa_sigqueue(long pid, long sig, long value);
long oa_set_euid_sync(long uid);
long oa_set_sched_priority(long target, long priority);
int oa_sig_remote_check(void);
void oa_sig_reset_pending(void);
unsigned long oa_sig_interrupt_count(void);
void oa_sig_mask_sync(unsigned long mask) __attribute__((__weak__));
void oa_nocldwait_sync(int on) __attribute__((__weak__));
long oa_exec_restore_pending(void);
unsigned long oa_exec_fd_cursor(int fd);
void oa_exec_fd_restore(int fd, const char *path, unsigned long cursor);
long oa_mprotect(void *addr, unsigned long len, int prot);
long oa_msync(void *addr, unsigned long len);
long oa_fstat(int fd, oa_stat_t *st);
long oa_fsync(int fd);
long oa_ftruncate(int fd, unsigned long len);
long oa_rename(const char *oldpath, const char *newpath);
long oa_symlink(const char *target, const char *linkpath);
long oa_link(const char *oldpath, const char *newpath);
long oa_readlink(const char *path, char *buf, unsigned long len);
long oa_lstat(const char *path, oa_stat_t *st);
long oa_chmod(const char *path, unsigned int mode);
long oa_fchmod(int fd, unsigned int mode);
long oa_chown(const char *path, int uid, int gid);
long oa_lchown(const char *path, int uid, int gid);
long oa_fchown(int fd, int uid, int gid);
long oa_getpid(void);
long oa_getppid(void);
long oa_gettid(void);
long oa_getuid(void);
/* Active desktop account name (world-readable /etc/active-user written by
 * the login manager) and its per-user configuration file path. */
long oa_active_user(char *buf, unsigned long cap);
int oa_user_home_path(char *out, unsigned long cap, const char *file);
long oa_geteuid(void);
long oa_setuid(long uid);
long oa_getgid(void);
long oa_getegid(void);
long oa_exit(int code);
long oa_exit_group(int code);
long oa_set_tls(unsigned long tls);
unsigned long oa_get_tls(void);
long oa_clone(int flags, void (*entry)(void *), void *arg,
              void *stack_top, unsigned long tls);
long oa_clone_tid(int flags, void (*entry)(void *), void *arg,
                  void *stack_top, unsigned long tls, int *ptid);
long oa_thread_interrupt(long tid);
long oa_tkill(long tid, long sig);
void oa_sig_register_trampoline(unsigned long addr);
long oa_current_tid(void) __attribute__((__weak__));
long oa_yield(void);
int oa_sig_fork_prepare(void);
void oa_sig_fork_child(int parent_tid);
long oa_futex_wait(void *uaddr, unsigned int value, int priv);
long oa_futex_wait_timeout(void *uaddr, unsigned int value,
                           unsigned long timeout_ms, int priv);
long oa_futex_wake(void *uaddr, int count, int priv);
long oa_brk(unsigned long addr);
long oa_sleep_ms(unsigned long ms);
long oa_getcpu(void);
long oa_setaffinity(int pid, int cpu);
long oa_ps(char *buf, unsigned long len);
long oa_poweroff(void);
void oa_puts(const char *s);
void oa_put_num(long value);
int oa_uname(oa_utsname_t *out);
int oa_snprintf(char *buf, unsigned long size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int oa_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
long oa_read_line(char *buf, int max);
int oa_split_line(char *line, char **argv, int max);
void oa_make_path(char *out, unsigned long size, const char *name);

#endif
