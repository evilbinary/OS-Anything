#ifndef OA_MUSL_INTERNAL_H
#define OA_MUSL_INTERNAL_H

#include <stddef.h>

#define OA_MUSL_SYSCALL_UNHANDLED 0x7fffffffffffffffL

long musl_sys_fs(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_mm(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_proc(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_ipc(long nr, long a0, long a1, long a2, long a3, long a4, long a5);
long musl_sys_thread(long nr, long a0, long a1, long a2, long a3, long a4, long a5);

long long musl_clock_ms_for(int clk);

void __oa_musl_syscall_stub(const char *name, long nr, long a0, long a1,
                            long a2, long a3, long a4, long a5);
void __oa_musl_clear_child_tid(void);

void musl_exec_prepare(void);
void musl_exec_abort(void);
void musl_exec_restore(void);

#ifndef MREMAP_MAYMOVE
#define MREMAP_MAYMOVE 1
#endif

#endif
