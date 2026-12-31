#ifndef OA_MUSL_INTERNAL_H
#define OA_MUSL_INTERNAL_H

#include <stddef.h>

#define OA_MUSL_SYSCALL_UNHANDLED 0x7fffffffffffffffL

long musl_sys_fs(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_mm(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_proc(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_ipc(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_net(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_thread(long nr, long a0, long a1, long a2, long a3, long a4, long a5);

long long musl_clock_ms_for(int clk);

void __oa_musl_syscall_stub(const char *name, long nr, long a0, long a1,
                            long a2, long a3, long a4, long a5);
void __oa_musl_clear_child_tid(void);
void __oa_musl_thread_register(int tid);
unsigned int __oa_musl_euid(void);
unsigned long long __oa_musl_memlock_cur(void);
int __oa_musl_mlock_future(void);
int __oa_musl_mlock_active(void);
long __oa_musl_cancel_check(long nr);
long __cancel(void);
void __testcancel(void);

void musl_exec_prepare(void);
void musl_exec_abort(void);
void musl_exec_restore(void);
long musl_resolve_at(int dirfd, const char *path, char *out,
                     unsigned long cap);
long musl_fd_path_for_exec(int fd, char *out, unsigned long cap);
int musl_fd_open_flags(int fd, int *out);
int musl_gencat_build(const char *out, const char *in);

#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif

#ifndef AT_EMPTY_PATH
#define AT_EMPTY_PATH 0x1000
#endif

#ifndef SPLICE_F_MOVE
#define SPLICE_F_MOVE 1
#endif
#ifndef SPLICE_F_NONBLOCK
#define SPLICE_F_NONBLOCK 2
#endif
#ifndef SPLICE_F_MORE
#define SPLICE_F_MORE 4
#endif
#ifndef SPLICE_F_GIFT
#define SPLICE_F_GIFT 8
#endif

#endif
