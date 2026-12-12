/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_MK_H
#define OA_MK_H

#define MK_MSG_WORDS 6
#define MK_TIMER_HZ 100

#define MK_EP_CONSOLE 1
#define MK_EP_CLOCK 2
#define MK_EP_SHELL 3

#define MK_SYS_IPC_RECV 2
#define MK_SYS_IPC_REPLY 3
#define MK_SYS_IPC_CALL 4
#define MK_SYS_CLOCK_GET 5
#define MK_SYS_IPC_TRY_RECV 6
#define MK_SYS_YIELD 7
#define MK_SYS_EXIT 8
#define MK_SYS_TASK_INFO 9
#define MK_SYS_SPAWN 10
#define MK_SYS_WAIT 11

#define MK_EVENT_IPC (1UL << 0)
#define MK_EVENT_UART (1UL << 1)

#define MK_OP_CONSOLE_WRITE 1
#define MK_OP_CONSOLE_READ 2
#define MK_OP_CLOCK_GET 1
#define MK_OP_CLOCK_SLEEP 2
#define MK_OP_SHELL_START 1
#define MK_OP_REPLY 0

#define MK_EAGAIN (-11)
#define MK_EBUSY (-16)
#define MK_EINVAL (-22)

typedef struct {
    unsigned long label;
    unsigned long words[MK_MSG_WORDS];
    long from;
    long code;
} mk_msg_t;

long mk_syscall6(long nr, long a0, long a1, long a2, long a3, long a4,
                 long a5);
long mk_ipc_call(int ep, mk_msg_t *msg);
long mk_ipc_recv(int ep, mk_msg_t *msg);
long mk_ipc_try_recv(int ep, mk_msg_t *msg);
long mk_ipc_reply(mk_msg_t *msg);
unsigned long mk_wait(unsigned long mask);
long mk_clock_get(void);
long mk_task_info(char *buf, unsigned long len);
long mk_spawn(const char *name);
void mk_yield(void);
void mk_exit(int code) __attribute__((noreturn));

void *memcpy(void *dst, const void *src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);
unsigned long mk_strlen(const char *s);
void mk_msg_set(mk_msg_t *msg, const char *text, unsigned long len);
long mk_console_write(const char *text, unsigned long len);
long mk_console_puts(const char *text);
long mk_console_readline(char *buf, unsigned long max);
void mk_print_u(unsigned long value);
long mk_clock_rpc(unsigned long op, unsigned long arg);
void mk_sleep(unsigned long ms);

#endif
