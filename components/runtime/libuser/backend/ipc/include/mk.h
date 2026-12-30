/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_MK_H
#define OA_MK_H

#include "oa_ipc.h"
#include "mk_syscall.h"
#include "service.h"

/* Private libuser transport names; not exposed to component cores. */
typedef oa_ipc_msg_t mk_msg_t;
#define MK_MSG_WORDS OA_IPC_MSG_WORDS
#define MK_TIMER_HZ OA_IPC_TIMER_HZ

#define MK_EAGAIN (-11)
#define MK_EBUSY (-16)
#define MK_EINVAL (-22)
#define MK_EPIPE (-32)

long mk_syscall6(long nr, long a0, long a1, long a2, long a3, long a4,
                 long a5);
long mk_ipc_call_cap(int ep, unsigned int cap, mk_msg_t *msg);
long mk_ipc_call(int ep, mk_msg_t *msg);
long mk_ipc_send(int ep, mk_msg_t *msg);
void mk_ipc_bind_cap(int ep, unsigned int cap);
long mk_irq_attach(unsigned int role, unsigned long event_bit);
long mk_irq_attach_irq(unsigned int irq, unsigned long event_bit);
long mk_irq_detach(unsigned int role);
long mk_irq_detach_irq(unsigned int irq);
long mk_irq_revoke(unsigned int role);
long mk_irq_revoke_irq(unsigned int irq);
long mk_platform_irq(unsigned int role);
long mk_cap_transfer(int target_pid, unsigned int token, unsigned int rights);
long mk_cap_inspect(unsigned int token, unsigned int *kind,
                    unsigned int *object, unsigned int *rights);
long mk_cap_token(unsigned int kind, unsigned int object);
long mk_notify_create(unsigned int rights);
long mk_notify_grant(int target_pid, long id, unsigned int rights);
long mk_notify_signal(long id, unsigned long bits);
long mk_notify_signal_mode(long id, unsigned long bits, unsigned int mode);
long mk_notify_try_wait(long id, unsigned long mask);
long mk_notify_wait(long id, unsigned long mask);
long mk_notify_revoke(long id);
long mk_notify_destroy(long id);
long mk_shm_create(unsigned long size, unsigned int rights);
long mk_shm_create_flags(unsigned long size, unsigned int rights,
                         unsigned int flags);
long mk_shm_grant(int target_pid, long id, unsigned int rights);
/* va == 0 asks the kernel to allocate a free VA from the mmap arena and
 * returns that mapped VA; explicit va must be page aligned.  Both forms
 * return the mapped VA on success or a negative error code. */
long mk_shm_map(long id, unsigned long va, unsigned int prot);
long mk_shm_unmap(long id, unsigned long va);
long mk_shm_revoke(long id);
long mk_shm_destroy(long id);
long mk_shm_phys(long id);
long mk_ipc_recv(int ep, mk_msg_t *msg);
long mk_ipc_try_recv(int ep, mk_msg_t *msg);
long mk_ipc_reply(mk_msg_t *msg);
unsigned long mk_wait(unsigned long mask);
long mk_clock_get(void);
long mk_monotonic_ms(void);
long mk_task_info(char *buf, unsigned long len);
long mk_spawn(const char *name);
long mk_spawn_user(const char *name, long uid);
long mk_kill(int pid);
long mk_kill_sig(int pid, int sig);
long mk_sigtake(unsigned long mask);
long mk_exec_take(void);
long mk_getcpu(void);
long mk_cpu_count(void);
long mk_smp_debug(int which);
long mk_set_affinity(int pid, int cpu);
long mk_phys(const void *va);
long mk_map_phys(unsigned long pa, unsigned long size);
long mk_map_device(unsigned long pa, unsigned long size);
long mk_map_noncache(unsigned long pa, unsigned long size);
long mk_dma_alloc(unsigned long size, unsigned long align);
long mk_unmap_phys(unsigned long va, unsigned long size);
long mk_cache_flush(unsigned long va, unsigned long size);
long mk_reboot(void);
long mk_exec_image(const void *elf, unsigned long size, const char *name);
long mk_exec_image_args(const void *elf, unsigned long size,
                        const char *name, char *const argv[]);
/* Stream an ELF image into the kernel in chunks; max_size bounds the total
 * bytes accepted by write and commit spawns from the collected image. */
long mk_exec_image_begin(unsigned long max_size, const char *name);
long mk_exec_image_write(const void *data, unsigned long len);
long mk_exec_image_commit(void);
void mk_yield(void);
void mk_exit(int code) __attribute__((noreturn));

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);
unsigned long mk_strlen(const char *s);
void mk_msg_set(mk_msg_t *msg, const char *text, unsigned long len);
long mk_console_write_raw(const char *text, unsigned long len);
long mk_console_write_async(const char *text, unsigned long len);
long mk_console_write(const char *text, unsigned long len);
long mk_console_puts(const char *text);
long mk_console_readline(char *buf, unsigned long max);
void mk_print_u(unsigned long value);
long mk_clock_rpc(unsigned long op, unsigned long arg);
long mk_poweroff(void);
long mk_sleep_ticks(unsigned long ticks);
void mk_sleep(unsigned long ms);
long mk_getpid(void);
long mk_getppid(void);
long mk_getuid(void);
long mk_geteuid(void);
long mk_setuid(long uid);
long mk_getgid(void);
long mk_getegid(void);
long mk_gettid(void);
void mk_exit_group(int code) __attribute__((noreturn));
long mk_mmap(long addr, long len, long prot, long flags, long fd, long off);
long mk_munmap(long addr, long len);
long mk_mprotect(long addr, long len, long prot);
long mk_brk(unsigned long addr);
long mk_fork(void);
long mk_wait_raw(int pid, int *raw, int nohang);
long mk_set_tls(unsigned long tls);
long mk_get_tls(void);
long mk_exec_replace(const void *elf, unsigned long size,
                     char *const argv[], char *const envp[]);
long mk_app_image(const char *name, void *buf, unsigned long len);

#endif
