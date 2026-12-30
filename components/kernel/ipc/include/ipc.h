/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#ifndef OA_KERNEL_IPC_H
#define OA_KERNEL_IPC_H

#include "oa_ipc.h"

int ipc_init(void);
int ipc_create(unsigned int ep, int owner);
int ipc_grant(int pid, unsigned int ep);
int ipc_grant_rights(int pid, unsigned int ep, unsigned int rights);
int ipc_derive_rights(int pid, unsigned int parent, unsigned int rights);
int ipc_revoke(int pid, unsigned int ep);
int ipc_revoke_token(int pid, unsigned int token);
int ipc_revoke_endpoint(unsigned int ep);
int ipc_release(int pid);
int ipc_endpoint_owner(unsigned int ep);
/* ipc_call: msg.reserved != 0 selects a cap token; 0 uses the endpoint cap. */
void ipc_set_idle_hook(void (*fn)(void));
void ipc_set_wake_hook(void (*fn)(int pid));
void ipc_set_pick_hook(int (*fn)(int current));
long ipc_call(long ep, long msg_ptr);
long ipc_send(long ep, long msg_ptr);
long ipc_recv(long ep, long msg_ptr);
long ipc_try_recv(long ep, long msg_ptr);
long ipc_reply(long msg_ptr);
/* Kernel-originated one-way IPC message (used to mirror serial fault/exit
 * diagnostics to the userspace console log without blocking the kernel). */
int ipc_kernel_post_async(unsigned int ep, unsigned long label,
                          const char *text, unsigned long len);

#endif
