/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Microkernel syscall ABI: numbers, endpoint slots, operation labels and
 * notification bits shared by the kernel, syscall-mk and user library.
 */

#ifndef OA_MK_SYSCALL_H
#define OA_MK_SYSCALL_H

#define MK_EP_CONSOLE 1
#define MK_EP_CLOCK 2
#define MK_EP_SHELL 3
#define MK_EP_VFS 4
#define MK_EP_SERVICE 5
#define MK_EP_TEST 6
#define MK_EP_BLOCK 7
#define MK_EP_DISPLAY 8
#define MK_EP_NET 9
#define MK_EP_GPIO 10
#define MK_EP_FAN 11
#define MK_EP_XSERVER 12
#define MK_EP_INPUT 13
#define MK_EP_WLAN 14
#define MK_EP_IDENTITY 15
#define MK_EP_POLICY 16
#define MK_EP_AUDIT 17
#define MK_EP_LOGIN 18
#define MK_EP_GPU 19
#define MK_EP_LOG 20

#define MK_SYS_IPC_RECV 2
#define MK_SYS_IPC_REPLY 3
#define MK_SYS_IPC_CALL 4
#define MK_SYS_CLOCK_GET 5
#define MK_SYS_IPC_TRY_RECV 6
#define MK_SYS_YIELD 7
#define MK_SYS_EXIT 8
#define MK_SYS_TASK_INFO 9
#define MK_SYS_SPAWN 10
#define MK_SYS_GETCPU 11
#define MK_SYS_WAIT 12
#define MK_SYS_CAP_GRANT 13
#define MK_SYS_EP_OWNER 14
#define MK_SYS_CAP_REVOKE 15
#define MK_SYS_PHYS 16
#define MK_SYS_EXEC_IMAGE 17
#define MK_SYS_KILL 18
#define MK_SYS_CAP_REVOKE_EP 19
#define MK_SYS_CAP_DERIVE 20
#define MK_SYS_CAP_REVOKE_TOKEN 21
#define MK_SYS_IPC_SEND 22
#define MK_SYS_IRQ_ATTACH 23
#define MK_SYS_IRQ_DETACH 24
#define MK_SYS_SHM_CREATE 25
#define MK_SYS_SHM_GRANT 26
#define MK_SYS_SHM_MAP 27
#define MK_SYS_SHM_UNMAP 28
#define MK_SYS_SHM_REVOKE 29
#define MK_SYS_SHM_DESTROY 30
#define MK_SYS_PLATFORM_IRQ 31
#define MK_SYS_IRQ_REVOKE 32
#define MK_SYS_IRQ_ATTACH_ROLE 33
#define MK_SYS_IRQ_DETACH_ROLE 34
#define MK_SYS_IRQ_REVOKE_ROLE 35
#define MK_SYS_NOTIFY_CREATE 36
#define MK_SYS_NOTIFY_GRANT 37
#define MK_SYS_NOTIFY_SIGNAL 38
#define MK_SYS_NOTIFY_WAIT 39
#define MK_SYS_NOTIFY_REVOKE 40
#define MK_SYS_NOTIFY_DESTROY 41
#define MK_SYS_CAP_TRANSFER 42
#define MK_SYS_CAP_INSPECT 43
#define MK_SYS_CAP_TOKEN 44
#define MK_SYS_NOTIFY_TRY_WAIT 45
#define MK_SYS_AFFINITY 46
#define MK_SYS_CPU_COUNT 47
#define MK_SYS_MAP_PHYS 48
#define MK_SYS_UNMAP_PHYS 49
#define MK_SYS_CACHE_FLUSH 50
#define MK_SYS_REBOOT 51
#define MK_SYS_SLEEP_TICKS 52
#define MK_SYS_GETPID 53
#define MK_SYS_GETTID 54
#define MK_SYS_EXIT_GROUP 55
#define MK_SYS_MMAP 56
#define MK_SYS_MUNMAP 57
#define MK_SYS_MPROTECT 58
#define MK_SYS_BRK 59
#define MK_SYS_GETPPID 61
#define MK_SYS_DMA_ALLOC 62
#define MK_SYS_FORK 63
#define MK_SYS_WAITPID 64
#define MK_SYS_SET_TLS 65
#define MK_SYS_GET_TLS 66
#define MK_SYS_EXECVE 67
#define MK_SYS_APP_IMAGE 68
#define MK_SYS_SIGTAKE 69
#define MK_SYS_EXEC_TAKE 70
#define MK_SYS_MONOTONIC_MS 71
#define MK_SYS_POWEROFF 72
#define MK_SYS_GETUID 73
#define MK_SYS_GETEUID 74
#define MK_SYS_SETUID 75
#define MK_SYS_GETGID 76
#define MK_SYS_GETEGID 77
#define MK_SYS_SPAWN_USER 78
#define MK_SYS_SPIN_DELAY_US 79
#define MK_SYS_SECURE_CALL 80
#define MK_SYS_SHM_PHYS 81
#define MK_SYS_SMP_DEBUG 82

#define MK_CAP_OBJ_ENDPOINT 1
#define MK_CAP_OBJ_IRQ 2
#define MK_CAP_OBJ_SHM 3
#define MK_CAP_OBJ_DEVICE 4
#define MK_CAP_OBJ_NOTIFY 5

#define MK_IRQ_ROLE_UART 1
#define MK_IRQ_ROLE_TIMER 2
#define MK_IRQ_ROLE_BLOCK 3
#define MK_IRQ_ROLE_MAX 8

#define MK_NOTIFY_RIGHT_SIGNAL (1U << 0)
#define MK_NOTIFY_RIGHT_WAIT (1U << 1)

#define MK_NOTIFY_SIGNAL_WAKE_ALL 0
#define MK_NOTIFY_SIGNAL_WAKE_ONE 1

#define MK_SHM_READ (1U << 0)
#define MK_SHM_WRITE (1U << 1)

/* Optional mk_shm_create() flags (passed in the otherwise unused arg2). */
#define MK_SHM_CREATE_CONTIG (1U << 0)
#define MK_SHM_CREATE_NOCACHE (1U << 1)

#define MK_EVENT_IPC (1UL << 0)
#define MK_EVENT_UART (1UL << 1)
#define MK_EVENT_IRQ (1UL << 2)

#define MK_OP_CONSOLE_WRITE 1
#define MK_OP_CONSOLE_READ 2
#define MK_OP_CONSOLE_WRITE_ASYNC 3
#define MK_OP_LOG_WRITE 1
#define MK_OP_CLOCK_GET 1
#define MK_OP_CLOCK_SLEEP 2
#define MK_OP_SHELL_START 1
#define MK_OP_REPLY 0

void mk_klog_text(const char *text, unsigned long len);

#endif
