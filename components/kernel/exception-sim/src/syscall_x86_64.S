/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-29
 *
 * x86-64 user syscall bridge wrapper and fork continuation restore.
 */

#if defined(__x86_64__) || defined(_M_X64)

#if defined(__APPLE__)
#define SIM_SYM(name) _##name
#else
#define SIM_SYM(name) name
#endif

    .text

#if defined(_WIN32)
    .def sim_syscall_enter; .scl 2; .type 32; .endef
#endif
    .globl SIM_SYM(sim_syscall_enter)
    .p2align 4
SIM_SYM(sim_syscall_enter):
    push %r15
    push %r14
    push %r13
    push %r12
    push %r11
    push %r10
    push %r9
    push %r8
    push %rbp
    push %rdi
    push %rsi
    push %rdx
    push %rcx
    push %rbx
    push %rax
    sub $16, %rsp
    lea 136(%rsp), %rax
    mov %rax, 0(%rsp)
    mov (%rax), %rax
    mov %rax, 8(%rsp)
    sub $32, %rsp
#if defined(_WIN32)
    lea 32(%rsp), %rcx
#else
    lea 32(%rsp), %rdi
#endif
    call SIM_SYM(sim_syscall_entry_c)
    add $32, %rsp
    mov %rsp, %r10
    mov %rax, %r11
    mov 24(%r10), %rbx
    mov 48(%r10), %rsi
    mov 56(%r10), %rdi
    mov 64(%r10), %rbp
    mov 104(%r10), %r12
    mov 112(%r10), %r13
    mov 120(%r10), %r14
    mov 128(%r10), %r15
    lea 136(%r10), %rsp
    mov %r11, %rax
    ret

#if defined(_WIN32)
    .def sim_user_resume; .scl 2; .type 32; .endef
#endif
    .globl SIM_SYM(sim_user_resume)
    .p2align 4
SIM_SYM(sim_user_resume):
#if defined(_WIN32)
    mov %rcx, %r10
#else
    mov %rdi, %r10
#endif
    mov 0(%r10), %r11
    add $8, %r11
    mov 24(%r10), %rbx
    mov 48(%r10), %rsi
    mov 56(%r10), %rdi
    mov 64(%r10), %rbp
    mov 104(%r10), %r12
    mov 112(%r10), %r13
    mov 120(%r10), %r14
    mov 128(%r10), %r15
    mov %r11, %rsp
    xor %rax, %rax
    jmp *8(%r10)

#endif
