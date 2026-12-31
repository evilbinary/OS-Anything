/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * Replaceable microkernel syscall ABI.  The kernel keeps only privileged
 * image loading; this component owns the user-visible syscall table.
 */

#include "mk_syscall.h"
#include "aspace.h"
#include "cpu.h"
#include "context.h"
#include "exception.h"
#include "ipc.h"
#include "irq.h"
#include "loader.h"
#include "notify.h"
#include "cap.h"
#include "pmm.h"
#include "process.h"
#include "serial.h"
#include "smp.h"
#include "stdio.h"
#include "string.h"
#include "syscall.h"
#include "task_factory.h"
#include "timer.h"
#include "usercopy.h"

extern void oa_kernel_idle(void) __attribute__((noreturn));
extern void oa_kernel_idle_release(oa_aspace_t old_space)
    __attribute__((noreturn));
extern int oa_kernel_pick_next(int current);

static int g_init_pid;
static unsigned int g_platform_irqs[MK_IRQ_ROLE_MAX];

static void brk_reset_pid(int pid);

void mk_syscall_set_irq(unsigned int role, unsigned int irq) {
    if (role > 0 && role < MK_IRQ_ROLE_MAX) {
        g_platform_irqs[role] = irq;
    }
}

#define MK_SHM_MAX 16
/* Window surfaces are shared through one shm object; 4096 pages = 16 MiB
 * covers a full-screen 2048x1536x4 HiDPI xclient surface (12 MiB). */
#define MK_SHM_MAX_PAGES 4096
#define MK_SHM_PAGE 4096
#define MK_SHM_MAPS 32
#define MK_SHM_RIGHTS (MK_SHM_READ | MK_SHM_WRITE)

typedef struct {
    int used;
    int owner;
    void *pages[MK_SHM_MAX_PAGES];
    unsigned int pages_count;
    unsigned int maps;
    unsigned int flags;
    int destroy;
} mk_shm_t;

typedef struct {
    int used;
    int pid;
    int id;
    unsigned long va;
    unsigned int pages;
} mk_shm_map_t;

static mk_shm_t g_shms[MK_SHM_MAX];
static mk_shm_map_t g_shm_maps[MK_SHM_MAPS];

static mk_shm_t *shm_lookup(long id) {
    if (id <= 0 || id > MK_SHM_MAX) {
        return 0;
    }
    mk_shm_t *shm = &g_shms[id - 1];
    return shm->used ? shm : 0;
}

static void shm_release_slot(mk_shm_t *shm) {
    if (!shm) {
        return;
    }
    for (unsigned int i = 0; i < shm->pages_count; i++) {
        if (shm->pages[i]) {
            pmm_free(shm->pages[i]);
        }
    }
    memset(shm, 0, sizeof(*shm));
}

static void shm_maybe_free(mk_shm_t *shm) {
    if (shm && shm->used && shm->destroy && shm->maps == 0) {
        shm_release_slot(shm);
    }
}

/* NOCACHE SHM is mapped Normal non-cacheable into EL0 and may be read by
 * DMA/GPU masters.  The kernel zeros it through its cached linear mapping,
 * so those writes must be cleaned to the point of coherency before the
 * pages are handed out; otherwise stale DRAM contents remain visible until
 * the cache lines happen to evict. */
static void shm_clean_nocache(mk_shm_t *shm, unsigned int flags) {
    if (!shm || !(flags & MK_SHM_CREATE_NOCACHE) || shm->pages_count == 0) {
        return;
    }
    unsigned int i = 0;
    while (i < shm->pages_count) {
        unsigned long start = (unsigned long)shm->pages[i];
        unsigned int run = 1;
        while (i + run < shm->pages_count &&
               (unsigned long)shm->pages[i + run] ==
                   start + (unsigned long)run * MK_SHM_PAGE) {
            run++;
        }
        cpu_cache_clean_range(
            start, start + (unsigned long)run * MK_SHM_PAGE);
        i += run;
    }
}

static void shm_unmap_record(mk_shm_map_t *rec) {
    if (!rec || !rec->used) {
        return;
    }
    oa_aspace_t space = process_aspace(rec->pid);
    if (space && rec->pages > 0) {
        (void)aspace_unmap(space, rec->va,
                           (unsigned long)rec->pages * MK_SHM_PAGE);
    }
    mk_shm_t *shm = shm_lookup(rec->id);
    rec->used = 0;
    if (shm) {
        if (shm->maps > 0) {
            shm->maps--;
        }
        shm_maybe_free(shm);
    }
}

static void shm_unmap_all(long id) {
    for (int i = 0; i < MK_SHM_MAPS; i++) {
        mk_shm_map_t *rec = &g_shm_maps[i];
        if (rec->used && rec->id == (int)id) {
            shm_unmap_record(rec);
        }
    }
}

void shm_release(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < MK_SHM_MAPS; i++) {
        mk_shm_map_t *rec = &g_shm_maps[i];
        if (rec->used && rec->pid == pid) {
            shm_unmap_record(rec);
        }
    }
    for (int i = 0; i < MK_SHM_MAX; i++) {
        mk_shm_t *shm = &g_shms[i];
        if (!shm->used) {
            continue;
        }
        if (shm->owner == pid) {
            shm->destroy = 1;
        }
        shm_maybe_free(shm);
    }
    brk_reset_pid(pid);
}

static void shm_unmap_pid(int pid) {
    if (pid <= 0) {
        return;
    }
    for (int i = 0; i < MK_SHM_MAPS; i++) {
        mk_shm_map_t *rec = &g_shm_maps[i];
        if (rec->used && rec->pid == pid) {
            shm_unmap_record(rec);
        }
    }
}

static long sys_shm_create(long size, long rights, long a2, long a3, long a4,
                           long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || size <= 0 || size > MK_SHM_MAX_PAGES * MK_SHM_PAGE) {
        return -22;
    }
    unsigned int value = rights ? (unsigned int)rights : MK_SHM_RIGHTS;
    if ((value & ~MK_SHM_RIGHTS) != 0 || value == 0) {
        return -22;
    }
    unsigned int flags = (unsigned int)a2;
    if (flags & ~(MK_SHM_CREATE_CONTIG | MK_SHM_CREATE_NOCACHE)) {
        return -22;
    }
    unsigned int pages = (unsigned int)((size + MK_SHM_PAGE - 1) / MK_SHM_PAGE);
    for (int i = 0; i < MK_SHM_MAX; i++) {
        mk_shm_t *shm = &g_shms[i];
        if (shm->used) {
            continue;
        }
        memset(shm, 0, sizeof(*shm));
        if (flags & MK_SHM_CREATE_CONTIG) {
            void *base = pmm_alloc_contiguous_aligned(pages, 1);
            if (!base) {
                return -12;
            }
            memset(base, 0, (unsigned long)pages * MK_SHM_PAGE);
            for (unsigned int allocated = 0; allocated < pages; allocated++) {
                shm->pages[allocated] =
                    (void *)((unsigned long)base +
                             allocated * MK_SHM_PAGE);
            }
            shm->pages_count = pages;
        } else {
            int allocated = 0;
            for (; allocated < (int)pages; allocated++) {
                void *page = pmm_alloc();
                if (!page) {
                    break;
                }
                memset(page, 0, MK_SHM_PAGE);
                shm->pages[allocated] = page;
            }
            if (allocated != (int)pages) {
                shm->pages_count = (unsigned int)allocated;
                shm_release_slot(shm);
                return -12;
            }
            shm->pages_count = pages;
        }
        shm_clean_nocache(shm, flags);
        int token = cap_grant_base(pid, OA_CAP_OBJ_SHM,
                                    (unsigned int)(i + 1), value);
        if (token < 0) {
            shm_release_slot(shm);
            return token;
        }
        shm->used = 1;
        shm->owner = pid;
        shm->flags = flags;
        return i + 1;
    }
    return -12;
}

static long sys_shm_grant(long target, long id, long rights, long a3,
                          long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    mk_shm_t *shm = shm_lookup(id);
    if (pid <= 0 || target <= 0 || !shm) {
        return -22;
    }
    unsigned int have = cap_rights_any(pid, OA_CAP_OBJ_SHM,
                                        (unsigned int)id);
    unsigned int value = rights ? (unsigned int)rights : have;
    if (have == 0 || (value & ~have) != 0 || (value & ~MK_SHM_RIGHTS) != 0 ||
        value == 0) {
        return -1;
    }
    unsigned int slot = cap_token_any(pid, OA_CAP_OBJ_SHM,
                                      (unsigned int)id);
    if (slot == 0) {
        return -1;
    }
    int token = cap_transfer(pid, (int)target, slot, value);
    return token < 0 ? token : 0;
}

static long sys_shm_map(long id, long va, long prot, long a3, long a4,
                        long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    mk_shm_t *shm = shm_lookup(id);
    if (pid <= 0 || !shm || va < 0 ||
        (va != 0 && (va & (MK_SHM_PAGE - 1)) != 0)) {
        return -22;
    }
    unsigned int have = cap_rights_any(pid, OA_CAP_OBJ_SHM,
                                        (unsigned int)id);
    unsigned int value = (unsigned int)prot;
    if (have == 0 || (value & MK_SHM_READ) == 0 ||
        (value & ~MK_SHM_RIGHTS) != 0 || (value & ~have) != 0) {
        return -1;
    }
    oa_aspace_t space = process_aspace(pid);
    if (!space) {
        return -22;
    }
    mk_shm_map_t *rec = 0;
    for (int i = 0; i < MK_SHM_MAPS; i++) {
        if (!g_shm_maps[i].used) {
            rec = &g_shm_maps[i];
            break;
        }
    }
    if (!rec) {
        return -12;
    }
    unsigned long map_va = (unsigned long)va;
    int auto_va = va == 0;
    if (auto_va) {
        map_va = aspace_mmap_alloc(space, shm->pages_count);
        if (!map_va) {
            return -12;
        }
    }
    unsigned int mapped = 0;
    while (mapped < shm->pages_count) {
        /* pmm_alloc() usually hands out consecutive pages; map contiguous
         * runs in one call so a 3 MiB window surface triggers one TLB flush
         * instead of one per 4 KiB page. */
        unsigned int run = 1;
        while (mapped + run < shm->pages_count) {
            unsigned long prev = (unsigned long)shm->pages[mapped + run - 1];
            unsigned long cur = (unsigned long)shm->pages[mapped + run];
            if (cur != prev + MK_SHM_PAGE) {
                break;
            }
            run++;
        }
        unsigned long map_prot = value;
        if (shm->flags & MK_SHM_CREATE_NOCACHE) {
            map_prot |= OA_PROT_NOCACHE;
        }
        int rc = aspace_map_shared(space,
                                   map_va +
                                       (unsigned long)mapped * MK_SHM_PAGE,
                                   (unsigned long)shm->pages[mapped],
                                   (unsigned long)run * MK_SHM_PAGE,
                                   map_prot);
        if (rc != 0) {
            if (auto_va) {
                (void)aspace_unmap(
                    space, map_va,
                    (unsigned long)shm->pages_count * MK_SHM_PAGE);
            } else if (mapped > 0) {
                (void)aspace_unmap(
                    space, map_va,
                    (unsigned long)mapped * MK_SHM_PAGE);
            }
            return rc;
        }
        mapped += run;
    }
    rec->used = 1;
    rec->pid = pid;
    rec->id = (int)id;
    rec->va = map_va;
    rec->pages = shm->pages_count;
    shm->maps++;
    return (long)map_va;
}

static long sys_shm_unmap(long id, long va, long a2, long a3, long a4,
                          long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    mk_shm_t *shm = shm_lookup(id);
    if (pid <= 0 || !shm || va <= 0) {
        return -22;
    }
    for (int i = 0; i < MK_SHM_MAPS; i++) {
        mk_shm_map_t *rec = &g_shm_maps[i];
        if (rec->used && rec->pid == pid && rec->id == (int)id &&
            rec->va == (unsigned long)va) {
            shm_unmap_record(rec);
            return 0;
        }
    }
    return -22;
}

static long sys_shm_revoke(long id, long a1, long a2, long a3, long a4,
                           long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    mk_shm_t *shm = shm_lookup(id);
    if (pid <= 0 || !shm) {
        return -22;
    }
    if (shm->owner != pid) {
        return -1;
    }
    int rc = cap_revoke_object(OA_CAP_OBJ_SHM, (unsigned int)id);
    shm_unmap_all(id);
    return rc;
}

static long sys_shm_phys(long id, long a1, long a2, long a3, long a4,
                         long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    mk_shm_t *shm = shm_lookup(id);
    if (pid <= 0 || !shm) {
        return -22;
    }
    if (cap_rights_any(pid, OA_CAP_OBJ_SHM, (unsigned int)id) == 0) {
        return -1;
    }
    if ((shm->flags & MK_SHM_CREATE_CONTIG) == 0 ||
        shm->pages_count == 0) {
        return -22;
    }
    return (long)(unsigned long)shm->pages[0];
}

static long sys_shm_destroy(long id, long a1, long a2, long a3, long a4,
                            long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    mk_shm_t *shm = shm_lookup(id);
    if (pid <= 0 || !shm) {
        return -22;
    }
    if (shm->owner != pid) {
        return -1;
    }
    (void)cap_revoke_object(OA_CAP_OBJ_SHM, (unsigned int)id);
    shm_unmap_all(id);
    shm->destroy = 1;
    shm_maybe_free(shm);
    return 0;
}

void mk_klog_text(const char *text, unsigned long len) {
    if (!text || len == 0) {
        return;
    }
    unsigned long max = (OA_IPC_MSG_WORDS - 1) * sizeof(unsigned long);
    if (len > max) {
        len = max;
    }
    (void)ipc_kernel_post_async(OA_EP_LOG, OA_IPC_OP_LOG_WRITE, text, len);
}

void *mk_exit_current(int code) {
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    const char *name = pid > 0 ? process_name(pid) : "";
    if (!name || !name[0]) {
        name = "?";
    }
    {
        char line[96];
        int n = snprintf(line, sizeof(line),
                         "[oa] task exit pid=%d name=%s code=%d\n",
                         pid, name, code);
        if (n > 0) {
            if ((unsigned long)n > sizeof(line) - 1) {
                n = (int)(sizeof(line) - 1);
            }
            if (ipc_kernel_post_async(OA_EP_CONSOLE,
                                      OA_IPC_OP_CONSOLE_WRITE_ASYNC, line,
                                      (unsigned long)n) != 0) {
                serial_write(line, (unsigned long)n);
            }
            mk_klog_text(line, (unsigned long)n);
        }
    }
    if (pid > 0) {
        ipc_release(pid);
        irq_release(pid);
        notify_release(pid);
        shm_release(pid);
        process_exit(pid, code);
    }
    int next = pid > 0 ? oa_kernel_pick_next(pid) : 0;
    if (next <= 0) {
        int others = process_count();
        oa_process_info_t info;
        if (pid > 0 && process_info(pid, &info) == 0) {
            others--;
        }
        if (others <= 0) {
            serial_puts("[oa] microkernel: all clients done\n");
        }
        oa_kernel_idle_release(space);
    }
    void *next_frame = process_switch_to(next);
    if (space) {
        aspace_destroy(space);
    }
    return next_frame;
}

static void format_mem(char *buf, unsigned long size, unsigned long bytes) {
    if (bytes >= 1024UL * 1024UL) {
        unsigned long long mb10 =
            ((unsigned long long)bytes * 10ULL + 512ULL * 1024ULL) /
            (1024ULL * 1024ULL);
        unsigned long whole = (unsigned long)(mb10 / 10ULL);
        unsigned int frac = (unsigned int)(mb10 % 10ULL);
        if (frac != 0) {
            snprintf(buf, (size_t)size, "%lu.%uM", whole, frac);
        } else {
            snprintf(buf, (size_t)size, "%luM", whole);
        }
    } else {
        unsigned long kb = (bytes + 1023UL) / 1024UL;
        snprintf(buf, (size_t)size, "%luK", kb);
    }
}

static const char *process_state_name(int state) {
    if (state == 1) {
        return "runnable";
    }
    if (state == 2) {
        return "blocked";
    }
    if (state == 3) {
        return "dead";
    }
    if (state == 4) {
        return "stopped";
    }
    return "unknown";
}

static long sys_task_info(long ptr, long len, long a2, long a3, long a4,
                          long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (len <= 0 || len > 2048 ||
        !user_range_ok((const void *)ptr, (unsigned long)len)) {
        return -22;
    }
    char out[2048];
    int max = (int)sizeof(out);
    int pos = snprintf(out, (size_t)max,
                       "PID  PPID NAME            STATE     CPU LEVEL MEM     "
                       "EXIT  CPU%% UID\n");
    if (pos < 0) {
        pos = 0;
    }
    if (pos >= max) {
        pos = max - 1;
    }
    unsigned long long now_ticks = timer_ticks();
    for (oa_pid_t pid = process_first(); pid > 0; pid = process_next(pid)) {
        oa_process_info_t info;
        if (process_info(pid, &info) != 0) {
            continue;
        }
        int cpu = info.cpu >= 0 ? info.cpu : process_affinity(pid);
        if (cpu < 0) {
            cpu = 0;
        }
        char name[OA_PROCESS_NAME_MAX];
        const char *src = info.name[0] ? info.name : "?";
        int name_len = 0;
        while (src[name_len] && name_len < (int)sizeof(name) - 1) {
            name[name_len] = src[name_len];
            name_len++;
        }
        name[name_len] = 0;
        unsigned long long pct = 0;
        unsigned long long elapsed =
            now_ticks > info.start_ticks ? now_ticks - info.start_ticks : 0;
        if (elapsed > 0 && info.cpu_ticks > 0) {
            pct = (info.cpu_ticks * 100ULL + elapsed / 2ULL) / elapsed;
            if (pct > 100ULL) {
                pct = 100ULL;
            }
        }
        char mem[24];
        format_mem(mem, sizeof(mem), info.mem_bytes);
        char line[160];
        int n = sprintf(line,
                        "%-5ld%-5ld%-15.15s %-10s%-4d%-6s%-8s%-4ld  %3llu%% %-5u\n",
                        (long)pid, (long)info.parent, name,
                        process_state_name(info.state), cpu,
                        info.level == OA_PROCESS_LEVEL_USER ? "user"
                                                            : "kernel",
                        mem, (long)info.exit_code, pct, info.uid);
        if (n <= 0) {
            continue;
        }
        if (n > (int)sizeof(line) - 1) {
            n = (int)sizeof(line) - 1;
        }
        int room = max - 1 - pos;
        if (room <= 0) {
            break;
        }
        if (n > room) {
            n = room;
        }
        memcpy(out + pos, line, (unsigned long)n);
        pos += n;
    }
    if (pos > len) {
        pos = (int)len;
    }
    if (copy_to_user((void *)ptr, out, (unsigned long)pos) != 0) {
        return -22;
    }
    return pos;
}

static long sys_ipc_call(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_call(ep, msg_ptr);
}

static long sys_ipc_send(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_send(ep, msg_ptr);
}

static long sys_ipc_recv(long ep, long msg_ptr, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_recv(ep, msg_ptr);
}

static long sys_ipc_try_recv(long ep, long msg_ptr, long a2, long a3,
                             long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_try_recv(ep, msg_ptr);
}

static long sys_ipc_reply(long msg_ptr, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return ipc_reply(msg_ptr);
}

static long sys_wait(long mask, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || mask == 0) {
        return -22;
    }
    unsigned long events = process_take_events(pid, (unsigned long)mask);
    if (events != 0) {
        return (long)events;
    }
    (void)irq_rearm(pid, (unsigned long)mask);
    process_set_wait_mask(pid, (unsigned long)mask);
    process_block(pid, 0);
    int next = oa_kernel_pick_next(pid);
    if (next > 0) {
        syscall_set_switch_frame(process_switch_to(next));
        return 0;
    }
    oa_kernel_idle();
}

static long sys_sleep_ticks(long ticks, long a1, long a2, long a3, long a4,
                            long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || ticks <= 0) {
        return -22;
    }
    if (process_sleep_ticks(pid, (unsigned long long)ticks) != 0) {
        return -22;
    }
    int next = oa_kernel_pick_next(pid);
    if (next > 0) {
        syscall_set_switch_frame(process_switch_to(next));
        return 0;
    }
    oa_kernel_idle();
}

static long sys_irq_attach(long irq, long event, long a2, long a3, long a4,
                           long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (irq < 0 || irq >= 1020) {
        return -22;
    }
    return irq_attach(process_current(), (unsigned int)irq,
                      (unsigned long)event);
}

static int irq_role_resolve(long role, unsigned int *out) {
    if (!out || role <= 0 || role >= MK_IRQ_ROLE_MAX) {
        return -22;
    }
    unsigned int irq = g_platform_irqs[role];
    if (irq == 0) {
        return -22;
    }
    *out = irq;
    return 0;
}

static long sys_irq_attach_role(long role, long event, long a2, long a3,
                                  long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    unsigned int irq = 0;
    int rc = irq_role_resolve(role, &irq);
    if (rc != 0) {
        return rc;
    }
    return irq_attach(process_current(), irq, (unsigned long)event);
}

static long sys_irq_detach_role(long role, long a1, long a2, long a3, long a4,
                                long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    unsigned int irq = 0;
    int rc = irq_role_resolve(role, &irq);
    if (rc != 0) {
        return rc;
    }
    return irq_detach(process_current(), irq);
}

static long sys_irq_revoke_role(long role, long a1, long a2, long a3, long a4,
                                long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    unsigned int irq = 0;
    int rc = irq_role_resolve(role, &irq);
    if (rc != 0) {
        return rc;
    }
    int pid = process_current();
    (void)irq_detach(pid, irq);
    return irq_cap_revoke(pid, irq);
}

static long sys_irq_detach(long irq, long a1, long a2, long a3, long a4,
                           long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (irq < 0 || irq >= 1020) {
        return -22;
    }
    return irq_detach(process_current(), (unsigned int)irq);
}

static long sys_irq_revoke(long irq, long a1, long a2, long a3, long a4,
                           long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (irq < 0 || irq >= 1020) {
        return -22;
    }
    int pid = process_current();
    (void)irq_detach(pid, (unsigned int)irq);
    return irq_cap_revoke(pid, (unsigned int)irq);
}

static long sys_platform_irq(long role, long a1, long a2, long a3, long a4,
                             long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    unsigned int irq = 0;
    int rc = irq_role_resolve(role, &irq);
    return rc == 0 ? (long)irq : rc;
}

static long sys_notify_create(long rights, long a1, long a2, long a3,
                              long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return notify_create(process_current(), (unsigned int)rights);
}

static long sys_notify_grant(long target, long id, long rights, long a3,
                             long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    return notify_grant(process_current(), (int)target, id,
                        (unsigned int)rights);
}

static long sys_notify_signal(long id, long bits, long mode, long a3,
                              long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    return notify_signal_mode(process_current(), id, (unsigned long)bits,
                              (unsigned int)mode);
}

static long sys_notify_try_wait(long id, long mask, long a2, long a3,
                                long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return notify_wait_try(process_current(), id, (unsigned long)mask);
}

static long sys_notify_wait(long id, long mask, long a2, long a3, long a4,
                            long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    long ret = notify_wait_try(pid, id, (unsigned long)mask);
    if (ret != -11) {
        return ret;
    }
    int rc = notify_wait_register(pid, id, (unsigned long)mask);
    if (rc != 0) {
        return rc;
    }
    process_block(pid, 0);
    int next = oa_kernel_pick_next(pid);
    if (next > 0) {
        syscall_set_switch_frame(process_switch_to(next));
        return 0;
    }
    oa_kernel_idle();
}

static long sys_notify_revoke(long id, long a1, long a2, long a3, long a4,
                              long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return notify_revoke(process_current(), id);
}

static long sys_notify_destroy(long id, long a1, long a2, long a3, long a4,
                               long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return notify_destroy(process_current(), id);
}

static long sys_getcpu(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)cpu_id();
}

static long sys_affinity(long pid, long cpu, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int current = process_current();
    if (current != g_init_pid && current != (int)pid) {
        return -1;
    }
    return process_set_affinity((int)pid, (int)cpu);
}

static long sys_cpu_count(long a0, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)smp_online_count();
}

static long sys_smp_debug(long which, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
#if defined(__aarch64__)
    return smp_debug((int)which);
#else
    (void)which;
    return -95;
#endif
}

/* Exact wall-clock delay executed with IRQs masked in EL1.  EL0 busy waits
 * are preempted by the 1 ms round-robin tick (all default processes are
 * pinned to CPU0), which stretched the WCN reset -> BHI doorbell window from
 * ~180 ms to 500-700 ms and tripped PBL's timeout. */
static long sys_spin_delay_us(long microseconds, long a1, long a2, long a3,
                              long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (microseconds <= 0 || microseconds > 500000) {
        return -22;
    }
#if defined(__aarch64__)
    unsigned long long freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (!freq) {
        return -1;
    }
    unsigned long long want =
        (freq * (unsigned long long)microseconds + 999999ULL) / 1000000ULL;
    if (!want) {
        want = 1;
    }
    unsigned long long start, now;
    /* Keep this CPU in EL1 for the timing-critical window, but drop the
     * BKL while spinning so other CPUs and their timer IRQs are not stalled
     * waiting for this delay syscall to return. */
    smp_unlock();
    __asm__ volatile("isb" ::: "memory");
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(start));
    do {
        __asm__ volatile("isb" ::: "memory");
        __asm__ volatile("mrs %0, cntvct_el0" : "=r"(now));
    } while ((now - start) < want);
    smp_lock();
    return 0;
#else
    (void)microseconds;
    return -95;
#endif
}

static long sys_map_phys(long pa, long size, long flags, long a3, long a4,
                         long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || pa <= 0 || size <= 0) {
        return -22;
    }
    unsigned long base = (unsigned long)pa;
    unsigned long bytes = (unsigned long)size;
    if ((base & 0xFFFUL) || (bytes & 0xFFFUL) ||
        bytes > OA_USER_PHYS_SIZE) {
        return -22;
    }
    if (flags != 0 && flags != 1 && flags != 2) {
        return -22;
    }
    if (cap_rights_any(pid, OA_CAP_OBJ_DEVICE, 0) == 0) {
        return -1;
    }
    oa_aspace_t space = process_aspace(pid);
    if (!space) {
        return -22;
    }
    oa_aspace_map_type_t type = OA_ASPACE_MAP_NORMAL;
    if (flags == 1) {
        type = OA_ASPACE_MAP_DEVICE;
    } else if (flags == 2) {
        type = OA_ASPACE_MAP_NONCACHE;
    } else {
        pmm_reserve_range(base, bytes);
    }
    unsigned long va = aspace_map_phys(space, base, bytes, type);
    return va ? (long)va : -12;
}

static long sys_dma_alloc(long size, long align, long a2, long a3, long a4,
                          long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || size <= 0 || align <= 0) {
        return -22;
    }
    unsigned long bytes = (unsigned long)size;
    unsigned long alignment = (unsigned long)align;
    if ((bytes & 4095UL) != 0 || bytes > 16UL * 1024UL * 1024UL) {
        return -22;
    }
    if (alignment < 4096UL) {
        alignment = 4096UL;
    }
    /* WCN6855 coherent DMA needs power-of-two segment alignment up to the
     * 16 MiB arena size; the PMM allocator supports aligned contiguous runs. */
    if ((alignment & (alignment - 1UL)) != 0 ||
        alignment > 16UL * 1024UL * 1024UL) {
        return -22;
    }
    if (cap_rights_any(pid, OA_CAP_OBJ_DEVICE, 0) == 0) {
        return -1;
    }
    oa_aspace_t space = process_aspace(pid);
    if (!space) {
        return -22;
    }
    unsigned long pages = bytes / 4096UL;
    void *pa = pmm_alloc_contiguous_aligned(pages, alignment / 4096UL);
    if (!pa) {
        return -12;
    }
    unsigned long va = aspace_map_phys(space, (unsigned long)pa, bytes,
                                       OA_ASPACE_MAP_NONCACHE);
    if (!va) {
        return -12;
    }
    return (long)va;
}

static long sys_unmap_phys(long va, long size, long a2, long a3, long a4,
                           long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || va <= 0 || size <= 0 ||
        cap_rights_any(pid, OA_CAP_OBJ_DEVICE, 0) == 0) {
        return -22;
    }
    oa_aspace_t space = process_aspace(pid);
    if (!space) {
        return -22;
    }
    return aspace_unmap_phys(space, (unsigned long)va, (unsigned long)size);
}

static long sys_cache_flush(long va, long size, long a2, long a3, long a4,
                            long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (va <= 0 || size <= 0 ||
        !user_range_ok((const void *)va, (unsigned long)size)) {
        return -22;
    }
    unsigned long start = (unsigned long)va & ~63UL;
    unsigned long end =
        ((unsigned long)va + (unsigned long)size + 63UL) & ~63UL;
    if (end < start) {
        return -22;
    }
    cpu_cache_clean_range(start, end);
    return 0;
}

/* Generic SMCCC 32-bit-argument/64-bit-result secure call (SMC64, SIP).
 * Used by the GPU driver for the TrustZone PAS 13 / zap authentication
 * sequence.  Only processes holding a device capability may call it.
 * Continuation (x0 == 1) resumes with x0=1 and x6 from the previous reply,
 * matching the Qualcomm SCM busy protocol.  out[4] receives x0..x3. */
static long sys_secure_call(long a0, long a1, long a2, long a3, long a4,
                            long a5) {
#if !defined(__aarch64__)
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return -95;
#else
    int pid = process_current();
    if (pid <= 0 || a5 == 0 ||
        !user_range_ok((const void *)a5, 4 * sizeof(unsigned long)) ||
        cap_rights_any(pid, OA_CAP_OBJ_DEVICE, 0) == 0) {
        return -22;
    }
    unsigned long in1 = (unsigned long)a1;
    unsigned long in2 = (unsigned long)a2;
    unsigned long in3 = (unsigned long)a3;
    unsigned long in4 = (unsigned long)a4;
    unsigned long out[4] = {0, 0, 0, 0};
    unsigned long x6_cont = 0;
    int done = 0;
    for (int iter = 0; iter < 1024; iter++) {
        unsigned long v0 = iter == 0 ? (unsigned long)a0 : 1UL;
        unsigned long v6 = iter == 0 ? 0UL : x6_cont;
        register unsigned long x0 asm("x0") = v0;
        register unsigned long x1 asm("x1") = in1;
        register unsigned long x2 asm("x2") = in2;
        register unsigned long x3 asm("x3") = in3;
        register unsigned long x4 asm("x4") = in4;
        register unsigned long x5 asm("x5") = 0UL;
        register unsigned long x6 asm("x6") = v6;
        register unsigned long x7 asm("x7") = 0UL;
        __asm__ volatile("smc #0"
                         : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4),
                           "+r"(x5), "+r"(x6), "+r"(x7)
                         :
                         : "memory", "x8", "x9", "x10", "x11", "x12", "x13",
                           "x14", "x15", "x16", "x17");
        if (x0 != 1UL) {
            out[0] = x0;
            out[1] = x1;
            out[2] = x2;
            out[3] = x3;
            done = 1;
            break;
        }
        x6_cont = x6;
    }
    if (!done) {
        return -5;
    }
    if (copy_to_user((void *)a5, out, sizeof(out)) != 0) {
        return -14;
    }
    return (long)out[0];
#endif
}

static long sys_phys(long va, long a1, long a2, long a3, long a4,
                     long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (!user_range_ok((const void *)va, 1)) {
        return -22;
    }
    unsigned long pa = aspace_translate(aspace_current(), (unsigned long)va);
    return pa ? (long)pa : -22;
}

#define MK_EXEC_MAX (48UL * 1024UL * 1024UL)
#define MK_EXEC_ARGS_MAX 16
#define MK_EXEC_ARG_LEN 128
static unsigned char g_exec_image[MK_EXEC_MAX] __attribute__((aligned(16)));
static char g_exec_argv[MK_EXEC_ARGS_MAX][MK_EXEC_ARG_LEN];
static char g_exec_envp[MK_EXEC_ARGS_MAX][MK_EXEC_ARG_LEN];
static int g_exec_pending;
static int g_exec_stream_owner;
static unsigned long g_exec_stream_limit;
static unsigned long g_exec_stream_written;
static char g_exec_stream_name[OA_PROCESS_NAME_MAX];

static void exec_stream_reset(void) {
    g_exec_stream_owner = 0;
    g_exec_stream_limit = 0;
    g_exec_stream_written = 0;
    g_exec_stream_name[0] = 0;
}

int mk_syscall_take_exec_pending(void) {
    int pending = g_exec_pending;
    g_exec_pending = 0;
    return pending;
}

static int exec_collect_strings(long src_ptr, char dst[][MK_EXEC_ARG_LEN]) {
    if (!src_ptr) {
        return 0;
    }
    for (int n = 0; n < MK_EXEC_ARGS_MAX; n++) {
        unsigned long ptr = 0;
        const void *slot = (const void *)((unsigned long)src_ptr +
                                          (unsigned long)n *
                                              sizeof(unsigned long));
        if (copy_from_user(&ptr, slot, sizeof(ptr)) != 0) {
            return -14;
        }
        if (ptr == 0) {
            return n;
        }
        unsigned long i = 0;
        for (; i < MK_EXEC_ARG_LEN; i++) {
            char c = 0;
            if (copy_from_user(&c, (const void *)(ptr + i), 1) != 0) {
                return -14;
            }
            dst[n][i] = c;
            if (c == 0) {
                break;
            }
        }
        if (i == MK_EXEC_ARG_LEN) {
            return -7;
        }
    }
    return -7;
}

static int exec_build_args(int argc, int envc, unsigned long *sp_out,
                           unsigned long *argv_out, unsigned long *envp_out) {
    unsigned long top = OA_USER_STACK_BASE + OA_USER_REGION_SIZE;
    unsigned long ptr_bytes =
        (unsigned long)(argc + 1 + envc + 1) * sizeof(unsigned long);
    unsigned long str_bytes = 0;
    for (int i = 0; i < argc; i++) {
        str_bytes += strlen(g_exec_argv[i]) + 1UL;
    }
    for (int i = 0; i < envc; i++) {
        str_bytes += strlen(g_exec_envp[i]) + 1UL;
    }
    unsigned long total = ptr_bytes + str_bytes;
    if (total + 64UL > OA_USER_REGION_SIZE) {
        return -7;
    }
    unsigned long sp = (top - total) & ~15UL;
    unsigned long *ptrs = (unsigned long *)sp;
    unsigned long addr = sp + ptr_bytes;
    for (int i = 0; i < argc; i++) {
        unsigned long len = strlen(g_exec_argv[i]) + 1UL;
        ptrs[i] = addr;
        memcpy((void *)addr, g_exec_argv[i], len);
        addr += len;
    }
    ptrs[argc] = 0;
    unsigned long *envs =
        (unsigned long *)(sp + (unsigned long)(argc + 1) * sizeof(unsigned long));
    for (int i = 0; i < envc; i++) {
        unsigned long len = strlen(g_exec_envp[i]) + 1UL;
        envs[i] = addr;
        memcpy((void *)addr, g_exec_envp[i], len);
        addr += len;
    }
    envs[envc] = 0;
    *sp_out = sp;
    *argv_out = sp;
    *envp_out = sp + (unsigned long)(argc + 1) * sizeof(unsigned long);
    return 0;
}

static int copy_user_name(char *out, unsigned long cap,
                         const void *ptr) {
    if (!out || cap < 2 || !ptr || !user_range_ok(ptr, 1)) {
        return -22;
    }
    for (unsigned long i = 0; i + 1 < cap; i++) {
        char c = 0;
        if (copy_from_user(&c, (const char *)ptr + i, 1) != 0) {
            return -22;
        }
        out[i] = c;
        if (c == 0) {
            return 0;
        }
    }
    out[cap - 1] = 0;
    return 0;
}

static long sys_exec_image(long elf, long size, long name_ptr, long argv_ptr,
                           long a4, long a5) {
    (void)a4;
    (void)a5;
    if (size <= 0 || (unsigned long)size > MK_EXEC_MAX ||
        !user_range_ok((const void *)elf, (unsigned long)size) ||
        !user_range_ok((const void *)name_ptr, 1)) {
        return -22;
    }
    char name[OA_PROCESS_NAME_MAX];
    if (copy_user_name(name, sizeof(name), (const void *)name_ptr) != 0) {
        return -22;
    }
    int argc = 0;
    if (argv_ptr) {
        argc = exec_collect_strings(argv_ptr, g_exec_argv);
        if (argc < 0) {
            return argc;
        }
    }
    if (copy_from_user(g_exec_image, (const void *)elf,
                       (unsigned long)size) != 0) {
        return -22;
    }
    const char *argv_ptrs[MK_EXEC_ARGS_MAX];
    for (int i = 0; i < argc; i++) {
        argv_ptrs[i] = g_exec_argv[i];
    }
    return task_spawn_elf(g_exec_image, (unsigned long)size, name,
                          argv_ptrs, argc);
}

static long sys_exec_stream_begin(long max_size, long name_ptr, long a2,
                                  long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || max_size <= 0 ||
        (unsigned long)max_size > MK_EXEC_MAX ||
        !user_range_ok((const void *)name_ptr, 1)) {
        return -22;
    }
    if (g_exec_stream_owner != 0 && g_exec_stream_owner != pid) {
        return -16;
    }
    char name[OA_PROCESS_NAME_MAX];
    if (copy_user_name(name, sizeof(name), (const void *)name_ptr) != 0) {
        return -22;
    }
    exec_stream_reset();
    g_exec_stream_owner = pid;
    g_exec_stream_limit = (unsigned long)max_size;
    memcpy(g_exec_stream_name, name, sizeof(g_exec_stream_name));
    g_exec_stream_name[sizeof(g_exec_stream_name) - 1] = 0;
    return 0;
}

static long sys_exec_stream_write(long data, long len, long a2, long a3,
                                  long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || g_exec_stream_owner != pid || len <= 0) {
        return -22;
    }
    unsigned long n = (unsigned long)len;
    if (g_exec_stream_written > g_exec_stream_limit ||
        n > g_exec_stream_limit - g_exec_stream_written) {
        return -12;
    }
    if (!user_range_ok((const void *)data, n)) {
        return -14;
    }
    if (copy_from_user(g_exec_image + g_exec_stream_written,
                       (const void *)data, n) != 0) {
        return -14;
    }
    g_exec_stream_written += n;
    return (long)n;
}

static long sys_exec_stream_commit(long a0, long a1, long a2, long a3,
                                   long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0 || g_exec_stream_owner != pid ||
        g_exec_stream_written == 0) {
        return -22;
    }
    unsigned long size = g_exec_stream_written;
    char name[OA_PROCESS_NAME_MAX];
    memcpy(name, g_exec_stream_name, sizeof(name));
    name[sizeof(name) - 1] = 0;
    exec_stream_reset();
    return task_spawn_elf(g_exec_image, size, name, 0, 0);
}

static long sys_app_image(long name_ptr, long buf_ptr, long len, long a3,
                          long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (!user_range_ok((const void *)name_ptr, 1)) {
        return -22;
    }
    char name[OA_PROCESS_NAME_MAX];
    if (copy_user_name(name, sizeof(name), (const void *)name_ptr) != 0) {
        return -22;
    }
    const unsigned char *elf = 0;
    unsigned long size = 0;
    int rc = task_image_lookup(name, &elf, &size);
    if (rc != 0) {
        return rc;
    }
    if (!buf_ptr || len <= 0) {
        return (long)size;
    }
    if ((unsigned long)len < size) {
        return -12;
    }
    if (copy_to_user((void *)buf_ptr, elf, size) != 0) {
        return -14;
    }
    return (long)size;
}

static long sys_reboot(long a0, long a1, long a2, long a3, long a4,
                       long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)smp_system_reset();
}

static long sys_poweroff(long a0, long a1, long a2, long a3, long a4,
                         long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)smp_system_poweroff();
}

static long sys_clock_get(long a0, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != ipc_endpoint_owner(MK_EP_CLOCK)) {
        return -1;
    }
    return (long)timer_ticks();
}

/* Read-only monotonic uptime in milliseconds for every process.  Unlike
 * MK_SYS_CLOCK_GET, which is restricted to the clock service, this is a
 * direct syscall and never goes through the single-threaded clock user
 * service (so another client's sleep request cannot stall it). */
static long sys_monotonic_ms(long a0, long a1, long a2, long a3, long a4,
                             long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    unsigned long long ticks = timer_ticks();
    unsigned int hz = timer_freq();
    if (hz == 0) {
        return (long)ticks;
    }
    return (long)((ticks * 1000ULL) / hz);
}

static long sys_yield(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    int next = oa_kernel_pick_next(pid);
    if (next > 0) {
        syscall_set_switch_frame(process_switch_to(next));
    }
    return 0;
}

#define MK_MMAP_PAGE_SIZE 4096UL
#define MK_BRK_BYTES (1024UL * 1024UL)
#define MK_BRK_SLOTS 4

typedef struct {
    int used;
    int pid;
    unsigned long base;
    unsigned long current;
    unsigned long limit;
} mk_brk_slot_t;

static mk_brk_slot_t g_brk_slots[MK_BRK_SLOTS];

static int mk_align_len(long len, unsigned long *out) {
    if (len <= 0) {
        return -22;
    }
    unsigned long size = (unsigned long)len;
    if (size > OA_USER_MMAP_SIZE ||
        size > ~0UL - (MK_MMAP_PAGE_SIZE - 1UL)) {
        return -12;
    }
    size = (size + MK_MMAP_PAGE_SIZE - 1UL) & ~(MK_MMAP_PAGE_SIZE - 1UL);
    if (size > OA_USER_MMAP_SIZE) {
        return -12;
    }
    *out = size;
    return 0;
}

static int mk_check_prot(long raw, int default_rw, unsigned long *out) {
    unsigned long prot = (unsigned long)raw;
    if (default_rw && prot == 0) {
        prot = OA_PROT_READ | OA_PROT_WRITE;
    }
    if (prot & ~(OA_PROT_READ | OA_PROT_WRITE | OA_PROT_EXEC)) {
        return -22;
    }
    if (!(prot & OA_PROT_READ)) {
        return -13;
    }
    if ((prot & (OA_PROT_WRITE | OA_PROT_EXEC)) ==
        (OA_PROT_WRITE | OA_PROT_EXEC)) {
        return -13;
    }
    *out = prot;
    return 0;
}

static long sys_getpid(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_current();
}

static long sys_getppid(long a0, long a1, long a2, long a3, long a4,
                        long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0) {
        return 0;
    }
    oa_process_info_t info;
    if (process_info(pid, &info) != 0) {
        return 0;
    }
    return (long)info.parent;
}

static long sys_gettid(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return (long)process_current();
}

static long sys_getuid(long a0, long a1, long a2, long a3, long a4,
                       long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int uid = process_uid(process_current());
    return uid < 0 ? 0 : (long)uid;
}

static long sys_geteuid(long a0, long a1, long a2, long a3, long a4,
                        long a5) {
    return sys_getuid(a0, a1, a2, a3, a4, a5);
}

static long sys_setuid(long uid, long a1, long a2, long a3, long a4,
                       long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0) {
        return -1;
    }
    int current_uid = process_uid(pid);
    if (current_uid != 0) {
        return -1;
    }
    if (uid < 0 || uid > 65534) {
        return -22;
    }
    int rc = process_set_uid(pid, (int)uid);
    if (rc != 0) {
        return rc;
    }
    if (uid != 0) {
        /* Leaving root drops every kernel capability; user caps must be
         * installed explicitly by a trusted launcher/broker afterwards. */
        rc = cap_release(pid);
        if (rc != 0) {
            return rc;
        }
    }
    return 0;
}

static long sys_getgid(long a0, long a1, long a2, long a3, long a4,
                       long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return 0;
}

static long sys_getegid(long a0, long a1, long a2, long a3, long a4,
                        long a5) {
    return sys_getgid(a0, a1, a2, a3, a4, a5);
}

static long sys_mmap(long addr, long len, long prot_arg, long flags,
                     long fd, long off) {
    (void)addr;
    (void)flags;
    (void)off;
    if (fd >= 0) {
        return -95;
    }
    unsigned long size = 0;
    int rc = mk_align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    unsigned long prot = 0;
    rc = mk_check_prot(prot_arg, 1, &prot);
    if (rc != 0) {
        return rc;
    }
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    if (!space) {
        return -22;
    }
    unsigned long pages = size / MK_MMAP_PAGE_SIZE;
    unsigned long va = aspace_mmap_alloc(space, pages);
    if (!va) {
        return -12;
    }
    int arc = aspace_mmap_private(space, va, size);
    if (arc != 0) {
        (void)aspace_unmap(space, va, size);
        return (long)arc;
    }
    if (prot != (OA_PROT_READ | OA_PROT_WRITE)) {
        arc = aspace_protect(space, va, size, prot);
        if (arc != 0) {
            (void)aspace_unmap(space, va, size);
            return (long)arc;
        }
    }
    return (long)va;
}

static long sys_munmap(long addr, long len, long a2, long a3, long a4,
                       long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || (((unsigned long)addr) & (MK_MMAP_PAGE_SIZE - 1UL))) {
        return -22;
    }
    unsigned long size = 0;
    int rc = mk_align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    if (!space) {
        return -22;
    }
    return (long)aspace_unmap(space, (unsigned long)addr, size);
}

static long sys_mprotect(long addr, long len, long prot_arg, long a3,
                         long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (addr <= 0 || (((unsigned long)addr) & (MK_MMAP_PAGE_SIZE - 1UL))) {
        return -22;
    }
    unsigned long size = 0;
    int rc = mk_align_len(len, &size);
    if (rc != 0) {
        return rc;
    }
    unsigned long prot = 0;
    rc = mk_check_prot(prot_arg, 0, &prot);
    if (rc != 0) {
        return rc;
    }
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    if (!space) {
        return -22;
    }
    return (long)aspace_protect(space, (unsigned long)addr, size, prot);
}

static long sys_brk(long addr, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    if (!space) {
        return -22;
    }
    mk_brk_slot_t *slot = 0;
    for (int i = 0; i < MK_BRK_SLOTS; i++) {
        if (g_brk_slots[i].used && g_brk_slots[i].pid == pid) {
            slot = &g_brk_slots[i];
            break;
        }
        if (!g_brk_slots[i].used && !slot) {
            slot = &g_brk_slots[i];
        }
    }
    if (!slot) {
        return -11;
    }
    if (!slot->used) {
        unsigned long bytes = MK_BRK_BYTES;
        if (bytes > OA_USER_MMAP_SIZE) {
            bytes = OA_USER_MMAP_SIZE;
        }
        bytes &= ~(MK_MMAP_PAGE_SIZE - 1UL);
        if (bytes == 0) {
            return -12;
        }
        unsigned long pages = bytes / MK_MMAP_PAGE_SIZE;
        unsigned long va = aspace_mmap_alloc(space, pages);
        if (!va) {
            return -12;
        }
        int rc = aspace_mmap_private(space, va, bytes);
        if (rc != 0) {
            (void)aspace_unmap(space, va, bytes);
            return (long)rc;
        }
        slot->used = 1;
        slot->pid = pid;
        slot->base = va;
        slot->current = va;
        slot->limit = va + bytes;
    }
    if (addr == 0) {
        return (long)slot->current;
    }
    unsigned long target = (unsigned long)addr;
    if (target < slot->base || target > slot->limit) {
        return (long)slot->current;
    }
    slot->current = target;
    return (long)slot->current;
}

static void brk_reset_pid(int pid) {
    for (int i = 0; i < MK_BRK_SLOTS; i++) {
        if (g_brk_slots[i].used && g_brk_slots[i].pid == pid) {
            memset(&g_brk_slots[i], 0, sizeof(g_brk_slots[i]));
        }
    }
}

static long sys_exec_replace(long elf, long size, long argv_ptr,
                             long envp_ptr, long a4, long a5) {
    (void)a4;
    (void)a5;
    if (size <= 0 || (unsigned long)size > MK_EXEC_MAX ||
        !user_range_ok((const void *)elf, (unsigned long)size)) {
        return -22;
    }
    int pid = process_current();
    if (pid <= 0) {
        return -22;
    }
    if (copy_from_user(g_exec_image, (const void *)elf,
                       (unsigned long)size) != 0) {
        return -14;
    }
    int argc = exec_collect_strings(argv_ptr, g_exec_argv);
    if (argc < 0) {
        return argc;
    }
    int envc = exec_collect_strings(envp_ptr, g_exec_envp);
    if (envc < 0) {
        return envc;
    }
    oa_aspace_t old = process_aspace(pid);
    if (!old) {
        return -22;
    }
    void *frame = process_frame(pid);
    if (!frame) {
        return -22;
    }
    oa_aspace_t space = aspace_create();
    if (!space) {
        return -12;
    }
    if (aspace_switch(space) != 0) {
        (void)aspace_switch(old);
        aspace_destroy(space);
        return -22;
    }
    oa_loaded_image_t image;
    int rc = loader_load(g_exec_image, (unsigned long)size, &image);
    if (rc == 0) {
        if (image.base && image.size) {
            unsigned long end = image.base + image.size;
            for (unsigned long va = image.base; va < end; va += 4096UL) {
                if (aspace_translate(space, va) != 0) {
                    cpu_cache_clean_range(va, va + 4096UL);
                }
            }
            cpu_barrier();
        }
        (void)aspace_protect_code(space);
#if defined(__aarch64__)
        __asm__ volatile("dsb sy; ic iallu; isb" ::: "memory");
#else
        cpu_barrier();
        cpu_icache_invalidate();
#endif
    }
    if (rc != 0) {
        (void)aspace_switch(old);
        aspace_destroy(space);
        return rc;
    }
    unsigned long sp = 0;
    unsigned long argv_va = 0;
    unsigned long envp_va = 0;
    rc = exec_build_args(argc, envc, &sp, &argv_va, &envp_va);
    if (rc != 0) {
        (void)aspace_switch(old);
        aspace_destroy(space);
        return rc;
    }
    shm_unmap_pid(pid);
    if (process_set_aspace(pid, space) != 0) {
        (void)aspace_switch(old);
        aspace_destroy(space);
        return -22;
    }
    brk_reset_pid(pid);
    (void)process_signal_clear((oa_pid_t)pid);
    (void)process_mark_exec((oa_pid_t)pid);
    context_frame_init_user(frame, (void (*)(void *))image.entry, 0,
                            (void *)sp);
    process_set_user_args(pid, (unsigned long)argc, argv_va, envp_va);
    aspace_destroy(old);
    g_exec_pending = 1;
    return 0;
}

static long sys_exit(long code, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    void *next = mk_exit_current((int)code);
    syscall_set_switch_frame(next);
    return 0;
}

static long sys_exit_group(long code, long a1, long a2, long a3, long a4,
                           long a5) {
    return sys_exit(code, a1, a2, a3, a4, a5);
}

static long sys_cap_grant(long target, long ep, long rights, long a3,
                          long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != ipc_endpoint_owner(MK_EP_SERVICE)) {
        return -1;
    }
    if (target <= 0 || ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    unsigned int value = rights ? (unsigned int)rights : 0xFFFFFFFFu;
    return ipc_grant_rights((int)target, (unsigned int)ep, value);
}

static long sys_cap_revoke(long target, long ep, long a2, long a3, long a4,
                           long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != ipc_endpoint_owner(MK_EP_SERVICE)) {
        return -1;
    }
    if (target <= 0 || ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    return ipc_revoke((int)target, (unsigned int)ep);
}

static long sys_cap_revoke_ep(long ep, long a1, long a2, long a3, long a4,
                              long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != ipc_endpoint_owner(MK_EP_SERVICE)) {
        return -1;
    }
    if (ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    return ipc_revoke_endpoint((unsigned int)ep);
}

static long sys_cap_derive(long parent, long rights, long a2, long a3,
                           long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (parent <= 0 || rights <= 0) {
        return -22;
    }
    return ipc_derive_rights(process_current(), (unsigned int)parent,
                             (unsigned int)rights);
}

static long sys_cap_revoke_token(long token, long a1, long a2, long a3,
                                 long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (token <= 0) {
        return -22;
    }
    return ipc_revoke_token(process_current(), (unsigned int)token);
}

static long sys_cap_transfer(long target, long token, long rights, long a3,
                             long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (target <= 0 || token <= 0) {
        return -22;
    }
    return cap_transfer(process_current(), (int)target, (unsigned int)token,
                        (unsigned int)rights);
}

static long sys_cap_inspect(long token, long kind_ptr, long object_ptr,
                            long rights_ptr, long a4, long a5) {
    (void)a4;
    (void)a5;
    if (token <= 0 || !kind_ptr || !object_ptr || !rights_ptr ||
        !user_range_ok((const void *)kind_ptr, sizeof(unsigned int)) ||
        !user_range_ok((const void *)object_ptr, sizeof(unsigned int)) ||
        !user_range_ok((const void *)rights_ptr, sizeof(unsigned int))) {
        return -22;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    int rc = cap_inspect(process_current(), (unsigned int)token, &kind,
                         &object, &rights);
    if (rc != 0) {
        return rc;
    }
    if (copy_to_user((void *)kind_ptr, &kind, sizeof(kind)) != 0 ||
        copy_to_user((void *)object_ptr, &object, sizeof(object)) != 0 ||
        copy_to_user((void *)rights_ptr, &rights, sizeof(rights)) != 0) {
        return -22;
    }
    return 0;
}

static long sys_cap_token(long kind, long object, long a2, long a3, long a4,
                          long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (kind <= 0 || kind > OA_CAP_OBJ_NOTIFY || object < 0 ||
        (object == 0 && kind != OA_CAP_OBJ_DEVICE)) {
        return -22;
    }
    unsigned int token = cap_root_token(process_current(), (unsigned int)kind,
                                        (unsigned int)object);
    return token ? (long)token : -2;
}

static long sys_ep_owner(long ep, long a1, long a2, long a3, long a4,
                         long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_current() != ipc_endpoint_owner(MK_EP_SERVICE)) {
        return -1;
    }
    if (ep <= 0 || ep >= OA_IPC_MAX_ENDPOINTS) {
        return -22;
    }
    return ipc_endpoint_owner((unsigned int)ep);
}

static long sys_spawn(long name_ptr, long a1, long a2, long a3, long a4,
                      long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    char name[OA_PROCESS_NAME_MAX];
    if (copy_user_name(name, sizeof(name), (const void *)name_ptr) != 0) {
        return -22;
    }
    return task_spawn_image(name);
}

static long sys_spawn_user(long name_ptr, long uid, long a2, long a3,
                           long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    if (process_uid(process_current()) != 0) {
        return -1;
    }
    if (uid < 0 || uid > 65534) {
        return -22;
    }
    char name[OA_PROCESS_NAME_MAX];
    if (copy_user_name(name, sizeof(name), (const void *)name_ptr) != 0) {
        return -22;
    }
    return task_spawn_image_uid(name, (int)uid);
}

static long sys_kill(long pid, long sig, long a2, long a3, long a4, long a5) {
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int maxsig = (int)(sizeof(unsigned long) * 8);
    if (maxsig > OA_PROCESS_NSIG) {
        maxsig = OA_PROCESS_NSIG;
    }
    if (pid <= 0 || sig < 0 || sig > maxsig) {
        return -22;
    }
    oa_process_info_t info;
    if (process_info((oa_pid_t)pid, &info) != 0) {
        return -3;
    }
    int caller_uid = process_uid(process_current());
    if (caller_uid < 0) {
        return -1;
    }
    if (caller_uid != 0 && (int)info.uid != caller_uid) {
        return -1;
    }
    if (sig == 0) {
        return 0;
    }
    if (sig == 9) {
        long rc = task_kill((int)pid);
        return rc < 0 ? (rc == -22 ? -3 : rc) : 0;
    }
    return process_signal_send((oa_pid_t)pid, (int)sig,
                               (int)process_current());
}

static long sys_sigtake(long mask, long a1, long a2, long a3, long a4,
                        long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0) {
        return 0;
    }
    int sig = 0;
    int sender = 0;
    if (process_signal_take((oa_pid_t)pid, (unsigned long)mask,
                            &sig, &sender) != 0 ||
        sig <= 0) {
        return 0;
    }
    return ((long)(unsigned int)sender << 8) | (long)(sig & 0xff);
}

static long sys_exec_take(long a0, long a1, long a2, long a3, long a4,
                          long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    return pid > 0 ? (long)process_take_exec((oa_pid_t)pid) : 0;
}

static long sys_fork(long a0, long a1, long a2, long a3, long a4, long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0) {
        return -22;
    }
    oa_aspace_t old = process_aspace(pid);
    if (!old) {
        return -22;
    }
    oa_aspace_t space = aspace_clone(old);
    if (!space) {
        return -12;
    }
    oa_pid_t child = process_fork(pid, space);
    if (child <= 0) {
        aspace_destroy(space);
        return (long)child;
    }
    if (cap_inherit(pid, child) != 0) {
        int code = 0;
        (void)process_exit(child, -9);
        (void)process_try_wait(child, &code);
        aspace_destroy(space);
        return -12;
    }
    for (int i = 0; i < MK_BRK_SLOTS; i++) {
        if (g_brk_slots[i].used && g_brk_slots[i].pid == pid) {
            for (int j = 0; j < MK_BRK_SLOTS; j++) {
                if (!g_brk_slots[j].used) {
                    g_brk_slots[j] = g_brk_slots[i];
                    g_brk_slots[j].pid = child;
                    break;
                }
            }
            break;
        }
    }
    return (long)child;
}

static long sys_set_tls(long tls, long a1, long a2, long a3, long a4,
                       long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0) {
        return -22;
    }
    struct oa_context *ctx = process_context((oa_pid_t)pid);
    if (!ctx) {
        return -22;
    }
    return context_set_tls(ctx, (unsigned long)tls) == OA_CONTEXT_OK ? 0 : -22;
}

static long sys_get_tls(long a0, long a1, long a2, long a3, long a4,
                        long a5) {
    (void)a0;
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    int pid = process_current();
    if (pid <= 0) {
        return 0;
    }
    struct oa_context *ctx = process_context((oa_pid_t)pid);
    return ctx ? (long)context_get_tls(ctx) : 0;
}

static long sys_waitpid(long pid, long raw_ptr, long nohang, long a3,
                        long a4, long a5) {
    (void)nohang;
    (void)a3;
    (void)a4;
    (void)a5;
    int current = process_current();
    if (current <= 0 || pid == 0) {
        return -22;
    }
    int code = 0;
    long rc = process_try_wait(pid > 0 ? (oa_pid_t)pid : (oa_pid_t)-1,
                               &code);
    if (rc < 0) {
        return rc;
    }
    if (raw_ptr) {
        if (!user_range_ok((const void *)raw_ptr, sizeof(code)) ||
            copy_to_user((void *)raw_ptr, &code, sizeof(code)) != 0) {
            return -14;
        }
    }
    return rc;
}

void mk_syscall_set_init(int init_pid) {
    g_init_pid = init_pid;
}

int mk_syscall_init(void) {
    if (syscall_register(MK_SYS_IPC_RECV, sys_ipc_recv) != 0 ||
        syscall_register(MK_SYS_IPC_TRY_RECV, sys_ipc_try_recv) != 0 ||
        syscall_register(MK_SYS_IPC_REPLY, sys_ipc_reply) != 0 ||
        syscall_register(MK_SYS_IPC_CALL, sys_ipc_call) != 0 ||
        syscall_register(MK_SYS_IPC_SEND, sys_ipc_send) != 0 ||
        syscall_register(MK_SYS_CLOCK_GET, sys_clock_get) != 0 ||
        syscall_register(MK_SYS_MONOTONIC_MS, sys_monotonic_ms) != 0 ||
        syscall_register(MK_SYS_TASK_INFO, sys_task_info) != 0 ||
        syscall_register(MK_SYS_SPAWN, sys_spawn) != 0 ||
        syscall_register(MK_SYS_SPAWN_USER, sys_spawn_user) != 0 ||
        syscall_register(MK_SYS_WAIT, sys_wait) != 0 ||
        syscall_register(MK_SYS_GETCPU, sys_getcpu) != 0 ||
        syscall_register(MK_SYS_AFFINITY, sys_affinity) != 0 ||
        syscall_register(MK_SYS_CPU_COUNT, sys_cpu_count) != 0 ||
        syscall_register(MK_SYS_SMP_DEBUG, sys_smp_debug) != 0 ||
        syscall_register(MK_SYS_SPIN_DELAY_US, sys_spin_delay_us) != 0 ||
        syscall_register(MK_SYS_MAP_PHYS, sys_map_phys) != 0 ||
        syscall_register(MK_SYS_UNMAP_PHYS, sys_unmap_phys) != 0 ||
        syscall_register(MK_SYS_CACHE_FLUSH, sys_cache_flush) != 0 ||
        syscall_register(MK_SYS_SECURE_CALL, sys_secure_call) != 0 ||
        syscall_register(MK_SYS_REBOOT, sys_reboot) != 0 ||
        syscall_register(MK_SYS_POWEROFF, sys_poweroff) != 0 ||
        syscall_register(MK_SYS_PHYS, sys_phys) != 0 ||
        syscall_register(MK_SYS_EXEC_IMAGE, sys_exec_image) != 0 ||
        syscall_register(MK_SYS_EXEC_BEGIN, sys_exec_stream_begin) != 0 ||
        syscall_register(MK_SYS_EXEC_WRITE, sys_exec_stream_write) != 0 ||
        syscall_register(MK_SYS_EXEC_COMMIT, sys_exec_stream_commit) != 0 ||
        syscall_register(MK_SYS_KILL, sys_kill) != 0 ||
        syscall_register(MK_SYS_CAP_GRANT, sys_cap_grant) != 0 ||
        syscall_register(MK_SYS_CAP_REVOKE, sys_cap_revoke) != 0 ||
        syscall_register(MK_SYS_CAP_REVOKE_EP, sys_cap_revoke_ep) != 0 ||
        syscall_register(MK_SYS_CAP_DERIVE, sys_cap_derive) != 0 ||
        syscall_register(MK_SYS_CAP_REVOKE_TOKEN, sys_cap_revoke_token) != 0 ||
        syscall_register(MK_SYS_CAP_TRANSFER, sys_cap_transfer) != 0 ||
        syscall_register(MK_SYS_CAP_INSPECT, sys_cap_inspect) != 0 ||
        syscall_register(MK_SYS_CAP_TOKEN, sys_cap_token) != 0 ||
        syscall_register(MK_SYS_IRQ_ATTACH, sys_irq_attach) != 0 ||
        syscall_register(MK_SYS_SLEEP_TICKS, sys_sleep_ticks) != 0 ||
        syscall_register(MK_SYS_IRQ_DETACH, sys_irq_detach) != 0 ||
        syscall_register(MK_SYS_IRQ_REVOKE, sys_irq_revoke) != 0 ||
        syscall_register(MK_SYS_PLATFORM_IRQ, sys_platform_irq) != 0 ||
        syscall_register(MK_SYS_IRQ_ATTACH_ROLE, sys_irq_attach_role) != 0 ||
        syscall_register(MK_SYS_IRQ_DETACH_ROLE, sys_irq_detach_role) != 0 ||
        syscall_register(MK_SYS_IRQ_REVOKE_ROLE, sys_irq_revoke_role) != 0 ||
        syscall_register(MK_SYS_NOTIFY_CREATE, sys_notify_create) != 0 ||
        syscall_register(MK_SYS_NOTIFY_GRANT, sys_notify_grant) != 0 ||
        syscall_register(MK_SYS_NOTIFY_SIGNAL, sys_notify_signal) != 0 ||
        syscall_register(MK_SYS_NOTIFY_TRY_WAIT, sys_notify_try_wait) != 0 ||
        syscall_register(MK_SYS_NOTIFY_WAIT, sys_notify_wait) != 0 ||
        syscall_register(MK_SYS_NOTIFY_REVOKE, sys_notify_revoke) != 0 ||
        syscall_register(MK_SYS_NOTIFY_DESTROY, sys_notify_destroy) != 0 ||
        syscall_register(MK_SYS_SHM_CREATE, sys_shm_create) != 0 ||
        syscall_register(MK_SYS_SHM_GRANT, sys_shm_grant) != 0 ||
        syscall_register(MK_SYS_SHM_MAP, sys_shm_map) != 0 ||
        syscall_register(MK_SYS_SHM_UNMAP, sys_shm_unmap) != 0 ||
        syscall_register(MK_SYS_SHM_REVOKE, sys_shm_revoke) != 0 ||
        syscall_register(MK_SYS_SHM_DESTROY, sys_shm_destroy) != 0 ||
        syscall_register(MK_SYS_SHM_PHYS, sys_shm_phys) != 0 ||
        syscall_register(MK_SYS_EP_OWNER, sys_ep_owner) != 0 ||
        syscall_register(MK_SYS_YIELD, sys_yield) != 0 ||
        syscall_register(MK_SYS_EXIT, sys_exit) != 0 ||
        syscall_register(MK_SYS_GETPID, sys_getpid) != 0 ||
        syscall_register(MK_SYS_GETPPID, sys_getppid) != 0 ||
        syscall_register(MK_SYS_GETUID, sys_getuid) != 0 ||
        syscall_register(MK_SYS_GETEUID, sys_geteuid) != 0 ||
        syscall_register(MK_SYS_SETUID, sys_setuid) != 0 ||
        syscall_register(MK_SYS_GETGID, sys_getgid) != 0 ||
        syscall_register(MK_SYS_GETEGID, sys_getegid) != 0 ||
        syscall_register(MK_SYS_DMA_ALLOC, sys_dma_alloc) != 0 ||
        syscall_register(MK_SYS_GETTID, sys_gettid) != 0 ||
        syscall_register(MK_SYS_EXIT_GROUP, sys_exit_group) != 0 ||
        syscall_register(MK_SYS_MMAP, sys_mmap) != 0 ||
        syscall_register(MK_SYS_MUNMAP, sys_munmap) != 0 ||
        syscall_register(MK_SYS_MPROTECT, sys_mprotect) != 0 ||
        syscall_register(MK_SYS_BRK, sys_brk) != 0 ||
        syscall_register(MK_SYS_FORK, sys_fork) != 0 ||
        syscall_register(MK_SYS_WAITPID, sys_waitpid) != 0 ||
        syscall_register(MK_SYS_SET_TLS, sys_set_tls) != 0 ||
        syscall_register(MK_SYS_GET_TLS, sys_get_tls) != 0 ||
        syscall_register(MK_SYS_EXECVE, sys_exec_replace) != 0 ||
        syscall_register(MK_SYS_APP_IMAGE, sys_app_image) != 0 ||
        syscall_register(MK_SYS_SIGTAKE, sys_sigtake) != 0 ||
        syscall_register(MK_SYS_EXEC_TAKE, sys_exec_take) != 0 ||
        syscall_register(60, sys_exit) != 0) {
        return -1;
    }
    return 0;
}
