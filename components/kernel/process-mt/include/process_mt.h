/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 */

#ifndef OA_PROCESS_MT_H
#define OA_PROCESS_MT_H

typedef int process_mt_pid_t;
typedef int process_mt_tid_t;
typedef void (*process_mt_entry_t)(void *);
struct oa_context;

#define OA_PROCESS_MT_NAME_MAX 16

#define OA_PROCESS_MT_LEVEL_KERNEL 0
#define OA_PROCESS_MT_LEVEL_USER 1

#define OA_PROCESS_MT_OK 0
#define OA_PROCESS_MT_EINVAL (-22)
#define OA_PROCESS_MT_ENOMEM (-12)
#define OA_PROCESS_MT_EAGAIN (-11)
#define OA_PROCESS_MT_ECHILD (-10)
#define OA_PROCESS_MT_EBUSY (-16)
#define OA_PROCESS_MT_EPERM (-1)
#define OA_PROCESS_MT_ESRCH (-3)

#define OA_PROCESS_MT_THREAD_FLAG_NONE 0u
#define OA_PROCESS_MT_THREAD_FLAG_DETACHED (1u << 0)

typedef struct {
    process_mt_pid_t pid;
    process_mt_pid_t parent;
    int level;
    int state;
    int cpu;
    int exit_code;
    unsigned long mem_bytes;
    unsigned long long cpu_ticks;
    unsigned long long start_ticks;
    char name[OA_PROCESS_MT_NAME_MAX];
} process_mt_info_t;

int process_mt_init(void);
int process_mt_info(process_mt_pid_t pid, process_mt_info_t *info);
int process_mt_set_name(process_mt_pid_t pid, const char *name);
const char *process_mt_name(process_mt_pid_t pid);
process_mt_pid_t process_mt_first(void);
process_mt_pid_t process_mt_next(process_mt_pid_t pid);
int process_mt_set_wait_mask(process_mt_pid_t pid, unsigned long mask);
unsigned long process_mt_take_events(process_mt_pid_t pid, unsigned long mask);
int process_mt_raise_event(process_mt_pid_t pid, unsigned long bits);
process_mt_pid_t process_mt_create(process_mt_entry_t entry,
                        void *arg,
                        void *user_stack_top,
                        void *kernel_stack,
                        unsigned long kernel_stack_size);
process_mt_pid_t process_mt_create_user(process_mt_entry_t entry,
                             void *arg,
                             void *user_stack_top,
                             void *aspace);
int process_mt_set_user_args(process_mt_pid_t pid,
                          unsigned long argc,
                          unsigned long argv,
                          unsigned long envp);
process_mt_pid_t process_mt_fork(process_mt_pid_t parent, void *aspace);
void *process_mt_frame(process_mt_pid_t pid);
int process_mt_set_frame(process_mt_pid_t pid, void *frame);
struct oa_context *process_mt_context(process_mt_pid_t pid);
void *process_mt_switch_to(process_mt_pid_t pid);
int process_mt_set_result(process_mt_pid_t pid, unsigned long value);
int process_mt_set_aspace(process_mt_pid_t pid, void *space);
void *process_mt_aspace(process_mt_pid_t pid);
process_mt_pid_t process_mt_current(void);
void process_mt_account_tick(void);
int process_mt_set_current(process_mt_pid_t pid);
int process_mt_count(void);
int process_mt_exit(process_mt_pid_t pid, int code);
process_mt_pid_t process_mt_next_runnable(process_mt_pid_t current);
int process_mt_exit_code(process_mt_pid_t pid);
int process_mt_is_runnable(process_mt_pid_t pid);
int process_mt_is_available(process_mt_pid_t pid);
int process_mt_affinity(process_mt_pid_t pid);
int process_mt_set_uid(process_mt_pid_t pid, unsigned int uid);
unsigned int process_mt_uid(process_mt_pid_t pid);
int process_mt_set_sched_priority(int target, int priority);
int process_mt_mark_kill(process_mt_pid_t pid);
int process_mt_kill_pending(process_mt_pid_t pid);
int process_mt_setpgid(process_mt_pid_t pid, process_mt_pid_t pgid);
int process_mt_getpgid(process_mt_pid_t pid);
int process_mt_setsid(process_mt_pid_t pid);
int process_mt_getsid(process_mt_pid_t pid);
int process_mt_mark_exec(process_mt_pid_t pid);
int process_mt_take_exec(process_mt_pid_t pid);
int process_mt_running_cpu(process_mt_pid_t pid);
int process_mt_set_affinity(process_mt_pid_t pid, int cpu);
int process_mt_is_blocked(process_mt_pid_t pid);
int process_mt_is_stopped(process_mt_pid_t pid);
int process_mt_stop(process_mt_pid_t pid);
int process_mt_stop_with_signal(process_mt_pid_t pid, int sig);
int process_mt_continue(process_mt_pid_t pid);
int process_mt_set_nocldwait(process_mt_pid_t pid, int on);
process_mt_pid_t process_mt_wait(process_mt_pid_t pid, int *code);
int process_mt_set_parent(process_mt_pid_t pid, process_mt_pid_t parent);
int process_mt_try_wait(process_mt_pid_t pid, int *code);
int process_mt_try_wait_opts(process_mt_pid_t pid, int *code, int options);
int process_mt_block(process_mt_pid_t pid, process_mt_pid_t waiting_for);
int process_mt_wake(process_mt_pid_t pid);
int process_mt_sleep_ticks(process_mt_pid_t pid, unsigned long long ticks);
int process_mt_wake_expired(unsigned long long now_ticks);

process_mt_tid_t process_mt_thread_create(process_mt_pid_t pid,
                                          process_mt_entry_t entry,
                                          void *arg,
                                          void *user_stack_top,
                                          void *kernel_stack,
                                          unsigned long kernel_stack_size,
                                          unsigned int flags);
process_mt_tid_t process_mt_thread_create_user(process_mt_pid_t pid,
                                               process_mt_entry_t entry,
                                               void *arg,
                                               void *user_stack_top,
                                               unsigned int flags);
int process_mt_thread_exit(process_mt_tid_t tid, int code);
int process_mt_thread_join(process_mt_tid_t tid, int *code);
int process_mt_thread_detach(process_mt_tid_t tid);
int process_mt_thread_set_tls(process_mt_tid_t tid, unsigned long tls);
unsigned long process_mt_thread_tls(process_mt_tid_t tid);
process_mt_tid_t process_mt_thread_current(void);
process_mt_pid_t process_mt_wait_block(process_mt_pid_t pid, int *code);
int process_mt_reap_orphans(void);
typedef void (*process_mt_cleanup_hook_t)(process_mt_pid_t pid);
int process_mt_set_cleanup_hook(process_mt_cleanup_hook_t fn);
int process_mt_add_cleanup_hook(process_mt_cleanup_hook_t fn);

typedef enum {
    OA_PROCESS_MT_EVENT_NONE = 0,
    OA_PROCESS_MT_EVENT_PROCESS_CREATE,
    OA_PROCESS_MT_EVENT_PROCESS_FORK,
    OA_PROCESS_MT_EVENT_PROCESS_REMOVE,
    OA_PROCESS_MT_EVENT_PROCESS_EXIT,
    OA_PROCESS_MT_EVENT_PARENT_STATUS,
    OA_PROCESS_MT_EVENT_THREAD_COPY,
    OA_PROCESS_MT_EVENT_THREAD_EXIT,
} process_mt_event_type_t;

typedef struct {
    process_mt_event_type_t type;
    process_mt_pid_t pid;
    process_mt_pid_t parent;
    process_mt_tid_t tid;
    process_mt_tid_t parent_tid;
    int code;
    int nocldwait;
} process_mt_event_t;

typedef int (*process_mt_lifecycle_hook_t)(const process_mt_event_t *ev);
int process_mt_add_lifecycle_hook(process_mt_lifecycle_hook_t fn);

#endif
