/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-10
 */

#ifndef OA_PROCESS_H
#define OA_PROCESS_H

typedef int oa_pid_t;
struct oa_context;

#define OA_PROCESS_NAME_MAX 16
#define OA_PROCESS_NSIG 64

#define OA_PROCESS_LEVEL_KERNEL 0
#define OA_PROCESS_LEVEL_USER 1

typedef struct {
    oa_pid_t pid;
    oa_pid_t parent;
    int level;
    int state;
    int cpu;
    int exit_code;
    unsigned long mem_bytes;
    unsigned long long cpu_ticks;
    unsigned long long start_ticks;
    char name[OA_PROCESS_NAME_MAX];
    unsigned int uid;
} oa_process_info_t;

int process_init(void);
int process_info(oa_pid_t pid, oa_process_info_t *info);
int process_uid(oa_pid_t pid);
int process_set_uid(oa_pid_t pid, int uid);
int process_set_name(oa_pid_t pid, const char *name);
const char *process_name(oa_pid_t pid);
oa_pid_t process_first(void);
oa_pid_t process_next(oa_pid_t pid);
int process_set_wait_mask(oa_pid_t pid, unsigned long mask);
unsigned long process_take_events(oa_pid_t pid, unsigned long mask);
int process_raise_event(oa_pid_t pid, unsigned long bits);
oa_pid_t process_create(void (*entry)(void *),
                        void *arg,
                        void *user_stack_top,
                        void *kernel_stack,
                        unsigned long kernel_stack_size);
oa_pid_t process_create_user(void (*entry)(void *),
                             void *arg,
                             void *user_stack_top,
                             void *aspace);
int process_set_user_args(oa_pid_t pid,
                          unsigned long argc,
                          unsigned long argv,
                          unsigned long envp);
oa_pid_t process_fork(oa_pid_t parent, void *aspace);
void *process_frame(oa_pid_t pid);
int process_set_frame(oa_pid_t pid, void *frame);
struct oa_context *process_context(oa_pid_t pid);
void *process_switch_to(oa_pid_t pid);
int process_set_result(oa_pid_t pid, unsigned long value);
int process_set_aspace(oa_pid_t pid, void *space);
void *process_aspace(oa_pid_t pid);
oa_pid_t process_current(void);
void process_account_tick(void);
int process_set_current(oa_pid_t pid);
int process_count(void);
int process_exit(oa_pid_t pid, int code);
oa_pid_t process_next_runnable(oa_pid_t current);
int process_exit_code(oa_pid_t pid);
int process_is_runnable(oa_pid_t pid);
int process_is_available(oa_pid_t pid);
int process_affinity(oa_pid_t pid);
int process_mark_kill(oa_pid_t pid);
int process_kill_pending(oa_pid_t pid);
int process_signal_send(oa_pid_t pid, int sig, int sender);
int process_signal_take(oa_pid_t pid, unsigned long mask,
                        int *sig, int *sender);
int process_signal_clear(oa_pid_t pid);
int process_mark_exec(oa_pid_t pid);
int process_take_exec(oa_pid_t pid);
int process_running_cpu(oa_pid_t pid);
int process_set_affinity(oa_pid_t pid, int cpu);
int process_is_blocked(oa_pid_t pid);
int process_is_stopped(oa_pid_t pid);
int process_stop(oa_pid_t pid);
int process_continue(oa_pid_t pid);
oa_pid_t process_wait(oa_pid_t pid, int *code);
int process_set_parent(oa_pid_t pid, oa_pid_t parent);
int process_try_wait(oa_pid_t pid, int *code);
int process_block(oa_pid_t pid, oa_pid_t waiting_for);
int process_wake(oa_pid_t pid);
int process_sleep_ticks(oa_pid_t pid, unsigned long long ticks);
int process_wake_expired(unsigned long long now_ticks);

int process_reap_orphans(void);

#endif
