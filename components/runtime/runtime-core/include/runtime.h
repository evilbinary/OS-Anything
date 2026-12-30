/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Runtime core: local iface lookup and runtime interface ops.
 */

#ifndef OA_RUNTIME_H
#define OA_RUNTIME_H

#include "iface.h"
#include "oa_ipc.h"

#define OA_RUNTIME_MAX_IFACES 32

#define OA_IFACE_MEM 1
#define OA_IFACE_SYNC 2
#define OA_IFACE_TIME 3
#define OA_IFACE_LOG 4
#define OA_IFACE_SCHED 5
#define OA_IFACE_TASK 6
#define OA_IFACE_FATAL 7
#define OA_IFACE_MMIO 8
#define OA_IFACE_IRQ 9
#define OA_IFACE_DMA 10

#define OA_ALLOC_ZERO (1U << 0)

#define OA_LOCK_SPIN 1
#define OA_LOCK_BLOCKING 2

#define OA_LOG_DEBUG 0
#define OA_LOG_INFO 1
#define OA_LOG_WARN 2
#define OA_LOG_ERROR 3

typedef struct oa_runtime oa_runtime_t;
typedef struct oa_runtime_ops oa_runtime_ops_t;

typedef struct {
    oa_u32_t size;
    oa_status_t (*alloc)(void *ctx, oa_u64_t size, oa_u64_t align,
                         oa_u32_t flags, void **out);
    void (*free)(void *ctx, void *ptr);
    void (*retain)(void *ctx, void *ptr);
    void (*release)(void *ctx, void *ptr);
} oa_mem_ops_t;

typedef struct oa_lock oa_lock_t;

typedef struct {
    oa_u32_t size;
    oa_status_t (*lock_create)(void *ctx, oa_u32_t kind, oa_lock_t **out);
    void (*lock_destroy)(void *ctx, oa_lock_t *lock);
    oa_status_t (*lock_acquire)(void *ctx, oa_lock_t *lock);
    oa_status_t (*lock_try)(void *ctx, oa_lock_t *lock);
    void (*lock_release)(void *ctx, oa_lock_t *lock);
} oa_sync_ops_t;

typedef struct {
    oa_u32_t size;
    oa_u64_t (*now_ns)(void *ctx);
} oa_time_ops_t;

typedef struct {
    oa_u32_t size;
    void (*write)(void *ctx, oa_u32_t level,
                  const oa_u8_t *data, oa_u64_t len);
} oa_log_ops_t;

typedef struct {
    oa_u32_t size;
    void (*yield)(void *ctx);
    oa_status_t (*sleep_ns)(void *ctx, oa_u64_t ns);
} oa_sched_ops_t;

typedef struct {
    oa_u32_t size;
    oa_u64_t (*task_id)(void *ctx);
    oa_u32_t (*cpu_id)(void *ctx);
} oa_task_ops_t;

typedef struct {
    oa_u32_t size;
    void (*terminate)(void *ctx, const oa_u8_t *msg, oa_u64_t len);
} oa_fatal_ops_t;

struct oa_runtime_ops {
    oa_u32_t size;
    oa_u32_t abi_version;

    oa_status_t (*get_iface)(oa_runtime_t *rt, oa_u32_t id,
                          oa_u32_t index, oa_iface_t *out);
    oa_u32_t (*count_iface)(oa_runtime_t *rt, oa_u32_t id);
};

struct oa_runtime {
    const oa_runtime_ops_t *ops;
    void *ctx;
    oa_u64_t ifaces;
};

typedef struct {
    oa_u32_t count;
    oa_iface_t ifaces[OA_RUNTIME_MAX_IFACES];
} oa_runtime_table_t;

oa_status_t runtime_init(oa_runtime_t *rt, oa_runtime_table_t *table);
oa_status_t runtime_add_iface(oa_runtime_t *rt, const oa_iface_t *iface);
oa_status_t runtime_register_iface(oa_runtime_t *rt, oa_u32_t id,
                                   oa_u32_t version, const void *ops);
oa_status_t runtime_register_default(oa_runtime_t *rt);
oa_runtime_t *runtime_default(void);

/* Unified runtime backend ops: implemented by runtime-user / runtime-kernel. */
typedef struct oa_runtime_backend {
    oa_u32_t size;

    /* core.log */
    long (*console_puts)(const char *text);
    long (*console_write)(const char *text, unsigned long len);
    long (*console_write_async)(const char *text, unsigned long len);

    /* core.time */
    long (*monotonic_ms)(void);
    long (*clock_get)(void);
    long (*clock_rpc)(unsigned long op, unsigned long arg);
    long (*sleep_ticks)(unsigned long ticks);
    void (*sleep)(unsigned long ms);

    /* core.sched */
    void (*yield)(void);

    /* core.task */
    long (*getpid)(void);
    long (*getuid)(void);
    long (*cpu_count)(void);
    long (*task_info)(char *buf, unsigned long len);
    long (*set_affinity)(int pid, int cpu);
    long (*smp_debug)(int which);
    long (*reboot)(void);

    /* system.process / core.fatal */
    long (*kill)(int pid);
    long (*kill_sig)(int pid, int sig);
    long (*spawn)(const char *name);
    long (*spawn_user)(const char *name, long uid);
    long (*exec_image)(const void *elf, unsigned long size, const char *name);
    long (*exec_image_args)(const void *elf, unsigned long size,
                            const char *name, char *const argv[]);
    long (*exec_image_begin)(unsigned long max_size, const char *name);
    long (*exec_image_write)(const void *data, unsigned long len);
    long (*exec_image_commit)(void);
    void (*exit)(int code);

    /* core.mem */
    long (*mmap)(long addr, long len, long prot, long flags, long fd,
                 long off);
    long (*munmap)(long addr, long len);

    /* resource.mmio / resource.dma */
    long (*map_device)(unsigned long pa, unsigned long size);
    long (*map_noncache)(unsigned long pa, unsigned long size);
    long (*map_phys)(unsigned long pa, unsigned long size);
    long (*phys)(const void *va);
    long (*dma_alloc)(unsigned long size, unsigned long align);
    long (*unmap_phys)(unsigned long va, unsigned long size);
    long (*cache_flush)(unsigned long va, unsigned long size);

    /* system.ipc */
    long (*ipc_call)(int ep, oa_ipc_msg_t *msg);
    long (*ipc_send)(int ep, oa_ipc_msg_t *msg);
    long (*ipc_recv)(int ep, oa_ipc_msg_t *msg);
    long (*ipc_try_recv)(int ep, oa_ipc_msg_t *msg);
    long (*ipc_reply)(oa_ipc_msg_t *msg);
    void (*ipc_bind_cap)(int ep, unsigned int cap);

    /* system.cap */
    long (*cap_token)(unsigned int kind, unsigned int object);
    long (*cap_inspect)(unsigned int token, unsigned int *kind,
                        unsigned int *object, unsigned int *rights);
    long (*cap_transfer)(int target_pid, unsigned int token,
                         unsigned int rights);
    long (*cap_grant)(int target_pid, int ep, unsigned int rights);
    long (*cap_revoke)(int target_pid, int ep);
    long (*cap_revoke_endpoint)(int ep);
    long (*cap_revoke_token)(unsigned int token);
    long (*endpoint_owner)(int ep);

    /* system.shm; va == 0 auto-allocates and returns the mapped VA */
    long (*shm_map)(long id, unsigned long va, unsigned int prot);
    long (*shm_unmap)(long id, unsigned long va);
    long (*shm_phys)(long id);

    /* system.irq */
    long (*irq_attach)(unsigned int role, unsigned long event_bit);
    unsigned long (*wait)(unsigned long mask);

    /* platform secure call / spin delay */
    long (*secure_call)(unsigned long call, unsigned long info,
                        unsigned long a, unsigned long b, unsigned long c,
                        unsigned long *out);
    long (*spin_delay_us)(unsigned long microseconds);
} oa_runtime_backend_t;

/* Public unified runtime facade (runtime-core). */
long rt_console_puts(const char *text);
long rt_console_write(const char *text, unsigned long len);
long rt_console_write_async(const char *text, unsigned long len);
long rt_monotonic_ms(void);
long rt_clock_get(void);
long rt_clock_rpc(unsigned long op, unsigned long arg);
long rt_sleep_ticks(unsigned long ticks);
void rt_sleep(unsigned long ms);
void rt_yield(void);
long rt_getpid(void);
long rt_getuid(void);
long rt_cpu_count(void);
long rt_task_info(char *buf, unsigned long len);
long rt_set_affinity(int pid, int cpu);
long rt_smp_debug(int which);
long rt_reboot(void);
long rt_kill(int pid);
long rt_kill_sig(int pid, int sig);
long rt_spawn(const char *name);
long rt_spawn_user(const char *name, long uid);
long rt_exec_image(const void *elf, unsigned long size, const char *name);
long rt_exec_image_args(const void *elf, unsigned long size,
                        const char *name, char *const argv[]);
/* Stream a file-backed ELF into the kernel without one large contiguous
 * userspace buffer; begin sets the maximum accepted size. */
long rt_exec_image_begin(unsigned long max_size, const char *name);
long rt_exec_image_write(const void *data, unsigned long len);
long rt_exec_image_commit(void);
void rt_exit(int code) __attribute__((noreturn));
long rt_mmap(long addr, long len, long prot, long flags, long fd, long off);
long rt_munmap(long addr, long len);
long rt_map_device(unsigned long pa, unsigned long size);
long rt_map_noncache(unsigned long pa, unsigned long size);
long rt_map_phys(unsigned long pa, unsigned long size);
long rt_phys(const void *va);
long rt_dma_alloc(unsigned long size, unsigned long align);
long rt_unmap_phys(unsigned long va, unsigned long size);
long rt_cache_flush(unsigned long va, unsigned long size);
long rt_ipc_call(int ep, oa_ipc_msg_t *msg);
long rt_ipc_send(int ep, oa_ipc_msg_t *msg);
long rt_ipc_recv(int ep, oa_ipc_msg_t *msg);
long rt_ipc_try_recv(int ep, oa_ipc_msg_t *msg);
long rt_ipc_reply(oa_ipc_msg_t *msg);
void rt_ipc_bind_cap(int ep, unsigned int cap);
long rt_cap_token(unsigned int kind, unsigned int object);
long rt_cap_inspect(unsigned int token, unsigned int *kind,
                    unsigned int *object, unsigned int *rights);
long rt_cap_transfer(int target_pid, unsigned int token, unsigned int rights);
long rt_cap_grant(int target_pid, int ep, unsigned int rights);
long rt_cap_revoke(int target_pid, int ep);
long rt_cap_revoke_endpoint(int ep);
long rt_cap_revoke_token(unsigned int token);
long rt_endpoint_owner(int ep);
/* va == 0 allocates a free VA from the mmap arena; returns mapped VA or <0 */
long rt_shm_map(long id, unsigned long va, unsigned int prot);
long rt_shm_unmap(long id, unsigned long va);
long rt_shm_phys(long id);
long rt_irq_attach(unsigned int role, unsigned long event_bit);
unsigned long rt_wait(unsigned long mask);
long rt_secure_call(unsigned long call, unsigned long info, unsigned long a,
                    unsigned long b, unsigned long c, unsigned long *out);
long rt_spin_delay_us(unsigned long microseconds);

#endif
