/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-21
 *
 * Kernel thread table (thread.v1).
 */

#ifndef OA_THREAD_H
#define OA_THREAD_H

typedef int oa_tid_t;
typedef void (*thread_entry_t)(void *);
struct oa_context;

#define OA_THREAD_NAME_MAX 16

#define OA_THREAD_FLAG_NONE 0u
#define OA_THREAD_FLAG_DETACHED (1u << 0)
#define OA_THREAD_FLAG_USER (1u << 1)
#define OA_THREAD_FLAG_FPU (1u << 2)
#define OA_THREAD_FLAG_ASPACE (1u << 3)
#define OA_THREAD_FLAG_KERNEL (1u << 4)

#define OA_THREAD_STATE_RUNNABLE 1
#define OA_THREAD_STATE_BLOCKED 2
#define OA_THREAD_STATE_EXITED 3

#define OA_THREAD_OK 0
#define OA_THREAD_EINVAL (-22)
#define OA_THREAD_EAGAIN (-11)
#define OA_THREAD_ENOMEM (-12)
#define OA_THREAD_ENOTSUP (-95)

typedef struct {
    oa_tid_t tid;
    int tgid;
    int state;
    int cpu;
    int exit_code;
    unsigned int flags;
    int detached;
    unsigned long tls;
    char name[OA_THREAD_NAME_MAX];
} oa_thread_info_t;

int thread_init(void);
int thread_count(void);
oa_tid_t thread_create(int tgid,
                       thread_entry_t entry,
                       void *arg,
                       void *user_stack_top,
                       void *kernel_stack,
                       unsigned long kernel_stack_size,
                       void *aspace,
                       unsigned int flags);
oa_tid_t thread_create_user(int tgid,
                            thread_entry_t entry,
                            void *arg,
                            void *user_stack_top,
                            void *aspace,
                            unsigned int flags);
oa_tid_t thread_clone(oa_tid_t parent,
                      int tgid,
                      void *kernel_stack,
                      unsigned long kernel_stack_size,
                      void *aspace,
                      unsigned int flags);
oa_tid_t thread_clone_user(oa_tid_t parent,
                           int tgid,
                           void *aspace,
                           unsigned int flags);
int thread_exit(oa_tid_t tid, int code);
int thread_exit_group(int tgid, int code);
int thread_detach(oa_tid_t tid);
int thread_join(oa_tid_t tid, int *code);
int thread_reap(void);
oa_tid_t thread_current(void);
oa_tid_t thread_self(void);
int thread_set_current(oa_tid_t tid);
void *thread_switch_to(oa_tid_t tid);
void *thread_frame(oa_tid_t tid);
int thread_set_frame(oa_tid_t tid, void *frame);
int thread_set_result(oa_tid_t tid, unsigned long value);
struct oa_context *thread_context(oa_tid_t tid);
int thread_set_tls(oa_tid_t tid, unsigned long tls);
unsigned long thread_tls(oa_tid_t tid);
int thread_set_name(oa_tid_t tid, const char *name);
const char *thread_name(oa_tid_t tid);
int thread_info(oa_tid_t tid, oa_thread_info_t *info);
oa_tid_t thread_first(void);
oa_tid_t thread_next(oa_tid_t tid);
int thread_is_runnable(oa_tid_t tid);
int thread_is_blocked(oa_tid_t tid);
int thread_is_available(oa_tid_t tid);
int thread_block(oa_tid_t tid);
int thread_wake(oa_tid_t tid);
int thread_stop(oa_tid_t tid);
int thread_continue(oa_tid_t tid);
int thread_affinity(oa_tid_t tid);
int thread_set_affinity(oa_tid_t tid, int cpu);
int thread_priority(oa_tid_t tid);
int thread_set_priority(oa_tid_t tid, int priority);
oa_tid_t thread_next_runnable(oa_tid_t current);

#endif
