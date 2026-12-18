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
#include "exception.h"
#include "ipc.h"
#include "irq.h"
#include "notify.h"
#include "cap.h"
#include "pmm.h"
#include "process.h"
#include "serial.h"
#include "smp.h"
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

void mk_syscall_set_irq(unsigned int role, unsigned int irq) {
    if (role > 0 && role < MK_IRQ_ROLE_MAX) {
        g_platform_irqs[role] = irq;
    }
}

#define MK_SHM_MAX 8
#define MK_SHM_MAX_PAGES 4
#define MK_SHM_PAGE 4096
#define MK_SHM_MAPS 32
#define MK_SHM_RIGHTS (MK_SHM_READ | MK_SHM_WRITE)

typedef struct {
    int used;
    int owner;
    void *pages[MK_SHM_MAX_PAGES];
    unsigned int pages_count;
    unsigned int maps;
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

static void shm_unmap_record(mk_shm_map_t *rec) {
    if (!rec || !rec->used) {
        return;
    }
    oa_aspace_t space = process_aspace(rec->pid);
    if (space) {
        for (unsigned int i = 0; i < rec->pages; i++) {
            (void)aspace_unmap(space, rec->va + (unsigned long)i * MK_SHM_PAGE,
                               MK_SHM_PAGE);
        }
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
}

static long sys_shm_create(long size, long rights, long a2, long a3, long a4,
                           long a5) {
    (void)a2;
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
    unsigned int pages = (unsigned int)((size + MK_SHM_PAGE - 1) / MK_SHM_PAGE);
    for (int i = 0; i < MK_SHM_MAX; i++) {
        mk_shm_t *shm = &g_shms[i];
        if (shm->used) {
            continue;
        }
        memset(shm, 0, sizeof(*shm));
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
        int token = cap_grant_base(pid, OA_CAP_OBJ_SHM,
                                    (unsigned int)(i + 1), value);
        if (token < 0) {
            shm->pages_count = pages;
            shm_release_slot(shm);
            return token;
        }
        shm->used = 1;
        shm->owner = pid;
        shm->pages_count = pages;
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
    if (pid <= 0 || !shm || va <= 0 || (va & (MK_SHM_PAGE - 1)) != 0) {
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
    unsigned int mapped = 0;
    for (; mapped < shm->pages_count; mapped++) {
        int rc = aspace_map_shared(space,
                                   (unsigned long)va +
                                       (unsigned long)mapped * MK_SHM_PAGE,
                                   (unsigned long)shm->pages[mapped],
                                   MK_SHM_PAGE, value);
        if (rc != 0) {
            for (unsigned int j = 0; j < mapped; j++) {
                (void)aspace_unmap(space,
                                   (unsigned long)va +
                                       (unsigned long)j * MK_SHM_PAGE,
                                   MK_SHM_PAGE);
            }
            return rc;
        }
    }
    rec->used = 1;
    rec->pid = pid;
    rec->id = (int)id;
    rec->va = (unsigned long)va;
    rec->pages = shm->pages_count;
    shm->maps++;
    return 0;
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

void *mk_exit_current(int code) {
    int pid = process_current();
    oa_aspace_t space = pid > 0 ? process_aspace(pid) : 0;
    serial_puts("[oa] task exit pid=");
    serial_putu((unsigned long long)pid);
    serial_puts(" code=");
    serial_putu((unsigned long long)(unsigned int)code);
    serial_putc('\n');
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
    process_reap_orphans();
    return next_frame;
}

static int append_str(char *buf, int pos, int max, const char *text) {
    while (*text && pos < max) {
        buf[pos++] = *text++;
    }
    return pos;
}

static int append_num(char *buf, int pos, int max, unsigned long value) {
    char tmp[20];
    int n = 0;
    if (value == 0) {
        tmp[n++] = '0';
    }
    while (value > 0) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0 && pos < max) {
        buf[pos++] = tmp[--n];
    }
    return pos;
}

static int append_pad(char *buf, int pos, int max, const char *text, int width) {
    int written = 0;
    while (*text && written < width && pos < max) {
        buf[pos++] = *text++;
        written++;
    }
    while (written < width && pos < max) {
        buf[pos++] = ' ';
        written++;
    }
    return pos;
}

static int append_int_pad(char *buf, int pos, int max, long value, int width) {
    char tmp[24];
    char digits[20];
    int n = 0;
    int d = 0;
    if (value < 0) {
        tmp[n++] = '-';
        value = -value;
    }
    unsigned long mag = (unsigned long)value;
    if (mag == 0) {
        digits[d++] = '0';
    }
    while (mag > 0) {
        digits[d++] = (char)('0' + (mag % 10));
        mag /= 10;
    }
    while (d > 0 && n < (int)sizeof(tmp)) {
        tmp[n++] = digits[--d];
    }
    int written = 0;
    for (int i = 0; i < n && pos < max; i++) {
        buf[pos++] = tmp[i];
        written++;
    }
    while (written < width && pos < max) {
        buf[pos++] = ' ';
        written++;
    }
    return pos;
}

static int append_mem_pad(char *buf, int pos, int max, unsigned long bytes,
                          int width) {
    char tmp[24];
    int n = 0;
    if (bytes >= 1024UL * 1024UL) {
        unsigned long long mb10 =
            ((unsigned long long)bytes * 10ULL + 512ULL * 1024ULL) /
            (1024ULL * 1024ULL);
        unsigned long whole = (unsigned long)(mb10 / 10ULL);
        unsigned int frac = (unsigned int)(mb10 % 10ULL);
        char digits[20];
        int d = 0;
        if (whole == 0) {
            digits[d++] = '0';
        }
        while (whole > 0) {
            digits[d++] = (char)('0' + (whole % 10UL));
            whole /= 10UL;
        }
        while (d > 0 && n < (int)sizeof(tmp) - 4) {
            tmp[n++] = digits[--d];
        }
        if (frac != 0) {
            tmp[n++] = '.';
            tmp[n++] = (char)('0' + frac);
        }
        tmp[n++] = 'M';
    } else {
        unsigned long kb = (bytes + 1023UL) / 1024UL;
        char digits[20];
        int d = 0;
        if (kb == 0) {
            digits[d++] = '0';
        }
        while (kb > 0) {
            digits[d++] = (char)('0' + (kb % 10UL));
            kb /= 10UL;
        }
        while (d > 0 && n < (int)sizeof(tmp) - 2) {
            tmp[n++] = digits[--d];
        }
        tmp[n++] = 'K';
    }
    tmp[n] = 0;
    return append_pad(buf, pos, max, tmp, width);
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
    int pos = 0;
    pos = append_pad(out, pos, max, "PID", 5);
    pos = append_pad(out, pos, max, "PPID", 5);
    pos = append_pad(out, pos, max, "NAME", 10);
    pos = append_pad(out, pos, max, "STATE", 10);
    pos = append_pad(out, pos, max, "CPU", 4);
    pos = append_pad(out, pos, max, "LEVEL", 6);
    pos = append_pad(out, pos, max, "MEM", 8);
    pos = append_str(out, pos, max, "EXIT  CPU%\n");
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
        pos = append_int_pad(out, pos, max, (long)pid, 5);
        pos = append_int_pad(out, pos, max, (long)info.parent, 5);
        char name[10];
        const char *src = info.name[0] ? info.name : "?";
        int name_len = 0;
        while (src[name_len] && name_len < (int)sizeof(name) - 1) {
            name[name_len] = src[name_len];
            name_len++;
        }
        name[name_len] = 0;
        pos = append_pad(out, pos, max, name, 10);
        pos = append_pad(out, pos, max, process_state_name(info.state), 10);
        pos = append_int_pad(out, pos, max, (long)cpu, 4);
        pos = append_pad(out, pos, max,
                         info.level == OA_PROCESS_LEVEL_USER ? "user" : "kernel",
                         6);
        pos = append_mem_pad(out, pos, max, info.mem_bytes, 8);
        pos = append_int_pad(out, pos, max, (long)info.exit_code, 0);
        unsigned long long pct = 0;
        unsigned long long elapsed =
            now_ticks > info.start_ticks ? now_ticks - info.start_ticks : 0;
        if (elapsed > 0 && info.cpu_ticks > 0) {
            pct = (info.cpu_ticks * 100ULL + elapsed / 2ULL) / elapsed;
            if (pct > 100ULL) {
                pct = 100ULL;
            }
        }
        pos = append_str(out, pos, max, "  ");
        pos = append_int_pad(out, pos, max, (long)pct, 3);
        pos = append_str(out, pos, max, "%\n");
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

static long sys_map_phys(long pa, long size, long a2, long a3, long a4,
                         long a5) {
    (void)a2;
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
    if (cap_rights_any(pid, OA_CAP_OBJ_DEVICE, 0) == 0) {
        return -1;
    }
    oa_aspace_t space = process_aspace(pid);
    if (!space) {
        return -22;
    }
    pmm_reserve_range(base, bytes);
    unsigned long va = aspace_map_phys(space, base, bytes);
    return va ? (long)va : -12;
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

#define MK_EXEC_MAX (512UL * 1024UL)
static unsigned char g_exec_image[MK_EXEC_MAX] __attribute__((aligned(16)));

static long sys_exec_image(long elf, long size, long name_ptr, long a3,
                           long a4, long a5) {
    (void)a3;
    (void)a4;
    (void)a5;
    if (size <= 0 || (unsigned long)size > MK_EXEC_MAX ||
        !user_range_ok((const void *)elf, (unsigned long)size) ||
        !user_range_ok((const void *)name_ptr, 1)) {
        return -22;
    }
    char name[16];
    if (copy_from_user(name, (const void *)name_ptr, sizeof(name) - 1) != 0) {
        return -22;
    }
    name[sizeof(name) - 1] = 0;
    if (copy_from_user(g_exec_image, (const void *)elf,
                       (unsigned long)size) != 0) {
        return -22;
    }
    return task_spawn_elf(g_exec_image, (unsigned long)size, name);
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
    char name[16];
    if (!user_range_ok((const void *)name_ptr, 1) ||
        copy_from_user(name, (const void *)name_ptr, sizeof(name) - 1) != 0) {
        return -22;
    }
    name[sizeof(name) - 1] = 0;
    return task_spawn_image(name);
}

static long sys_kill(long pid, long a1, long a2, long a3, long a4, long a5) {
    (void)a1;
    (void)a2;
    (void)a3;
    (void)a4;
    (void)a5;
    return task_kill((int)pid);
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
        syscall_register(MK_SYS_TASK_INFO, sys_task_info) != 0 ||
        syscall_register(MK_SYS_SPAWN, sys_spawn) != 0 ||
        syscall_register(MK_SYS_WAIT, sys_wait) != 0 ||
        syscall_register(MK_SYS_GETCPU, sys_getcpu) != 0 ||
        syscall_register(MK_SYS_AFFINITY, sys_affinity) != 0 ||
        syscall_register(MK_SYS_CPU_COUNT, sys_cpu_count) != 0 ||
        syscall_register(MK_SYS_MAP_PHYS, sys_map_phys) != 0 ||
        syscall_register(MK_SYS_UNMAP_PHYS, sys_unmap_phys) != 0 ||
        syscall_register(MK_SYS_CACHE_FLUSH, sys_cache_flush) != 0 ||
        syscall_register(MK_SYS_REBOOT, sys_reboot) != 0 ||
        syscall_register(MK_SYS_PHYS, sys_phys) != 0 ||
        syscall_register(MK_SYS_EXEC_IMAGE, sys_exec_image) != 0 ||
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
        syscall_register(MK_SYS_EP_OWNER, sys_ep_owner) != 0 ||
        syscall_register(MK_SYS_YIELD, sys_yield) != 0 ||
        syscall_register(MK_SYS_EXIT, sys_exit) != 0 ||
        syscall_register(60, sys_exit) != 0) {
        return -1;
    }
    return 0;
}
