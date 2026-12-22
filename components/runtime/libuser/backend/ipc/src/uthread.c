/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-22
 *
 * Co-operative user-space threads, futex waits and TLS switching for the
 * microkernel libuser IPC backend.
 */

#include "uthread.h"
#include "libuser.h"
#include "mk.h"

#if defined(__aarch64__)

#define OA_UTHREAD_MAX 8
#define OA_UTHREAD_FRAME_SIZE 240UL

#define UT_FREE 0
#define UT_READY 1
#define UT_BLOCKED 2
#define UT_RUNNING 3
#define UT_DEAD 4

typedef struct {
    unsigned long sp;
    void *wait_addr;
    unsigned long long deadline_ms;
    unsigned long tls;
    unsigned int wait_val;
    int tid;
    unsigned char state;
    unsigned char timed_out;
    unsigned char reserved[2];
} oa_uthread_t;

static oa_uthread_t g_ut[OA_UTHREAD_MAX];
static int g_ut_current;
static int g_ut_ready;
static int g_ut_next_tid;

extern void oa_uthread_switch_asm(unsigned long *from_sp,
                                  unsigned long to_sp);
extern void oa_uthread_trampoline(void);

__asm__(
    ".text\n"
    ".global oa_uthread_switch_asm\n"
    ".type oa_uthread_switch_asm,%function\n"
    "oa_uthread_switch_asm:\n"
    "    sub sp, sp, #240\n"
    "    stp x19, x20, [sp, #0]\n"
    "    stp x21, x22, [sp, #16]\n"
    "    stp x23, x24, [sp, #32]\n"
    "    stp x25, x26, [sp, #48]\n"
    "    stp x27, x28, [sp, #64]\n"
    "    stp x29, x30, [sp, #80]\n"
    "    stp q8, q9, [sp, #96]\n"
    "    stp q10, q11, [sp, #128]\n"
    "    stp q12, q13, [sp, #160]\n"
    "    stp q14, q15, [sp, #192]\n"
    "    mrs x2, fpcr\n"
    "    str x2, [sp, #224]\n"
    "    mrs x2, fpsr\n"
    "    str x2, [sp, #232]\n"
    "    mov x2, sp\n"
    "    str x2, [x0, #0]\n"
    "    mov sp, x1\n"
    "    ldr x2, [sp, #224]\n"
    "    msr fpcr, x2\n"
    "    ldr x2, [sp, #232]\n"
    "    msr fpsr, x2\n"
    "    ldp q8, q9, [sp, #96]\n"
    "    ldp q10, q11, [sp, #128]\n"
    "    ldp q12, q13, [sp, #160]\n"
    "    ldp q14, q15, [sp, #192]\n"
    "    ldp x19, x20, [sp, #0]\n"
    "    ldp x21, x22, [sp, #16]\n"
    "    ldp x23, x24, [sp, #32]\n"
    "    ldp x25, x26, [sp, #48]\n"
    "    ldp x27, x28, [sp, #64]\n"
    "    ldp x29, x30, [sp, #80]\n"
    "    add sp, sp, #240\n"
    "    ret\n"
    ".size oa_uthread_switch_asm, .-oa_uthread_switch_asm\n"
    ".global oa_uthread_trampoline\n"
    ".type oa_uthread_trampoline,%function\n"
    "oa_uthread_trampoline:\n"
    "    mov x0, x20\n"
    "    blr x19\n"
    "    bl oa_uthread_entry_done\n"
    "1:  b 1b\n"
    ".size oa_uthread_trampoline, .-oa_uthread_trampoline\n"
    ".text\n");

static unsigned long ut_get_tpidr(void) {
    unsigned long value;
    __asm__ volatile("mrs %0, tpidr_el0" : "=r"(value));
    return value;
}

static void ut_set_tpidr(unsigned long value) {
    __asm__ volatile("msr tpidr_el0, %0" :: "r"(value) : "memory");
}

static unsigned long long ut_now_ms(void) {
    long ms = oa_clock_ms();
    if (ms < 0) {
        return 0;
    }
    return (unsigned long long)ms;
}

static void ut_init(void) {
    if (g_ut_ready) {
        return;
    }
    for (int i = 0; i < OA_UTHREAD_MAX; i++) {
        g_ut[i].sp = 0;
        g_ut[i].wait_addr = 0;
        g_ut[i].deadline_ms = 0;
        g_ut[i].tls = 0;
        g_ut[i].wait_val = 0;
        g_ut[i].tid = 0;
        g_ut[i].state = UT_FREE;
        g_ut[i].timed_out = 0;
    }
    long tid = mk_gettid();
    if (tid <= 0) {
        tid = 1;
    }
    g_ut[0].tid = (int)tid;
    g_ut[0].tls = ut_get_tpidr();
    g_ut[0].state = UT_RUNNING;
    g_ut_current = 0;
    g_ut_next_tid = (int)tid + 1;
    if (g_ut_next_tid <= 0) {
        g_ut_next_tid = 1;
    }
    g_ut_ready = 1;
}

static void ut_poll_events(void) {
    unsigned long long now = 0;
    int have_now = 0;
    for (int i = 0; i < OA_UTHREAD_MAX; i++) {
        oa_uthread_t *t = &g_ut[i];
        if (t->state != UT_BLOCKED) {
            continue;
        }
        int woken = 0;
        if (t->wait_addr) {
            unsigned int word =
                *(volatile unsigned int *)t->wait_addr;
            if (word != t->wait_val) {
                t->state = UT_READY;
                t->wait_addr = 0;
                t->deadline_ms = 0;
                t->timed_out = 0;
                woken = 1;
            }
        }
        if (!woken && t->deadline_ms != 0) {
            if (!have_now) {
                now = ut_now_ms();
                have_now = 1;
            }
            if (now != 0 && now >= t->deadline_ms) {
                t->state = UT_READY;
                t->wait_addr = 0;
                t->deadline_ms = 0;
                t->timed_out = 1;
            }
        }
    }
}

static int ut_pick_ready(void) {
    for (int i = 0; i < OA_UTHREAD_MAX; i++) {
        if (g_ut[i].state == UT_READY) {
            return i;
        }
    }
    return -1;
}

static int ut_has_other_active(void) {
    for (int i = 0; i < OA_UTHREAD_MAX; i++) {
        if (i == g_ut_current) {
            continue;
        }
        unsigned char state = g_ut[i].state;
        if (state == UT_READY || state == UT_BLOCKED ||
            state == UT_RUNNING) {
            return 1;
        }
    }
    return 0;
}

static unsigned long long ut_next_deadline_delta(void) {
    unsigned long long now = ut_now_ms();
    if (now == 0) {
        return 0;
    }
    unsigned long long best = 0;
    for (int i = 0; i < OA_UTHREAD_MAX; i++) {
        oa_uthread_t *t = &g_ut[i];
        if (t->state != UT_BLOCKED || t->deadline_ms == 0) {
            continue;
        }
        if (t->deadline_ms <= now) {
            return 1;
        }
        unsigned long long delta = t->deadline_ms - now;
        if (best == 0 || delta < best) {
            best = delta;
        }
    }
    return best;
}

static void ut_switch_to(int next) {
    int from = g_ut_current;
    g_ut[from].tls = ut_get_tpidr();
    g_ut_current = next;
    (void)mk_set_tls(g_ut[next].tls);
    oa_uthread_switch_asm(&g_ut[from].sp, g_ut[next].sp);
}

static void ut_schedule(void) {
    for (;;) {
        ut_poll_events();
        int next = ut_pick_ready();
        if (next < 0) {
            unsigned long long delta = ut_next_deadline_delta();
            if (delta > 0) {
                if (delta > 1000000ULL) {
                    delta = 1000000ULL;
                }
                mk_sleep((unsigned long)delta);
                continue;
            }
            mk_yield();
            continue;
        }
        if (next == g_ut_current) {
            g_ut[next].state = UT_RUNNING;
            return;
        }
        g_ut[next].state = UT_RUNNING;
        ut_switch_to(next);
        return;
    }
}

int oa_uthread_gettid(void) {
    ut_init();
    if (g_ut_ready && g_ut_current >= 0 &&
        g_ut_current < OA_UTHREAD_MAX && g_ut[g_ut_current].tid > 0) {
        return g_ut[g_ut_current].tid;
    }
    return mk_gettid();
}

long oa_uthread_clone(int flags, void (*entry)(void *), void *arg,
                      void *stack_top, unsigned long tls) {
    (void)flags;
    if (!entry || !stack_top) {
        return -22;
    }
    ut_init();
    int slot = -1;
    for (int i = 1; i < OA_UTHREAD_MAX; i++) {
        if (g_ut[i].state == UT_FREE || g_ut[i].state == UT_DEAD) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -11;
    }
    unsigned long top = ((unsigned long)stack_top) & ~15UL;
    if (top < OA_UTHREAD_FRAME_SIZE + 64UL) {
        return -22;
    }
    unsigned long *frame =
        (unsigned long *)(top - OA_UTHREAD_FRAME_SIZE);
    for (unsigned long i = 0; i < OA_UTHREAD_FRAME_SIZE / 8; i++) {
        frame[i] = 0;
    }
    frame[0] = (unsigned long)entry;                /* x19 */
    frame[1] = (unsigned long)arg;                  /* x20 */
    frame[11] = (unsigned long)oa_uthread_trampoline; /* x30 */

    int tid = g_ut_next_tid++;
    if (tid <= 0) {
        g_ut_next_tid = 2;
        tid = 1;
    }
    oa_uthread_t *t = &g_ut[slot];
    t->sp = (unsigned long)frame;
    t->wait_addr = 0;
    t->deadline_ms = 0;
    t->tls = tls ? tls : ut_get_tpidr();
    t->wait_val = 0;
    t->tid = tid;
    t->state = UT_READY;
    t->timed_out = 0;
    return tid;
}

long oa_uthread_futex_wait(void *uaddr, unsigned int value) {
    if (!uaddr) {
        return -14;
    }
    if (*(volatile unsigned int *)uaddr != value) {
        return -11;
    }
    ut_init();
    int me = g_ut_current;
    oa_uthread_t *t = &g_ut[me];
    t->state = UT_BLOCKED;
    t->wait_addr = uaddr;
    t->wait_val = value;
    t->deadline_ms = 0;
    t->timed_out = 0;
    ut_schedule();
    t->timed_out = 0;
    return 0;
}

long oa_uthread_futex_wait_timeout(void *uaddr, unsigned int value,
                                   unsigned long timeout_ms) {
    if (!uaddr) {
        return -14;
    }
    if (*(volatile unsigned int *)uaddr != value) {
        return -11;
    }
    if (timeout_ms == 0) {
        return -110;
    }
    ut_init();
    int me = g_ut_current;
    oa_uthread_t *t = &g_ut[me];
    if (!ut_has_other_active()) {
        mk_sleep(timeout_ms);
        if (*(volatile unsigned int *)uaddr != value) {
            return 0;
        }
        return -110;
    }
    unsigned long long now = ut_now_ms();
    t->state = UT_BLOCKED;
    t->wait_addr = uaddr;
    t->wait_val = value;
    t->deadline_ms = now + (unsigned long long)timeout_ms;
    if (t->deadline_ms == 0) {
        t->deadline_ms = 1;
    }
    t->timed_out = 0;
    ut_schedule();
    int timed_out = t->timed_out;
    t->timed_out = 0;
    t->deadline_ms = 0;
    return timed_out ? -110 : 0;
}

long oa_uthread_futex_wake(void *uaddr, int count) {
    if (!uaddr || count == 0) {
        return 0;
    }
    if (!g_ut_ready) {
        return 0;
    }
    int limit = count < 0 ? OA_UTHREAD_MAX : count;
    int woken = 0;
    for (int i = 0; i < OA_UTHREAD_MAX && woken < limit; i++) {
        oa_uthread_t *t = &g_ut[i];
        if (t->state != UT_BLOCKED || t->wait_addr != uaddr) {
            continue;
        }
        t->state = UT_READY;
        t->wait_addr = 0;
        t->deadline_ms = 0;
        t->timed_out = 0;
        woken++;
    }
    return woken;
}

long oa_uthread_set_tls(unsigned long tls) {
    long rc = mk_set_tls(tls);
    if (g_ut_ready && g_ut_current >= 0 &&
        g_ut_current < OA_UTHREAD_MAX) {
        g_ut[g_ut_current].tls = tls;
    }
    return rc;
}

unsigned long oa_uthread_get_tls(void) {
    return ut_get_tpidr();
}

void oa_uthread_reset(void) {
    g_ut_ready = 0;
    g_ut_current = 0;
    g_ut_next_tid = 0;
    for (int i = 0; i < OA_UTHREAD_MAX; i++) {
        g_ut[i].sp = 0;
        g_ut[i].wait_addr = 0;
        g_ut[i].deadline_ms = 0;
        g_ut[i].tls = 0;
        g_ut[i].wait_val = 0;
        g_ut[i].tid = 0;
        g_ut[i].state = UT_FREE;
        g_ut[i].timed_out = 0;
    }
}

int oa_uthread_is_worker(void) {
    return g_ut_ready && g_ut_current > 0 &&
           g_ut_current < OA_UTHREAD_MAX;
}

void oa_uthread_entry_done(void) {
    oa_uthread_exit();
}

void oa_uthread_exit(void) {
    if (!g_ut_ready || g_ut_current <= 0) {
        mk_exit(0);
    }
    int me = g_ut_current;
    g_ut[me].state = UT_DEAD;
    g_ut[me].wait_addr = 0;
    g_ut[me].deadline_ms = 0;
    g_ut[me].timed_out = 0;
    ut_schedule();
    for (;;) {
        mk_yield();
    }
}

long oa_uthread_sleep_ms(unsigned long ms) {
    if (ms == 0) {
        return 0;
    }
    ut_init();
    if (!ut_has_other_active()) {
        mk_sleep(ms);
        return 0;
    }
    int me = g_ut_current;
    oa_uthread_t *t = &g_ut[me];
    unsigned long long now = ut_now_ms();
    t->state = UT_BLOCKED;
    t->wait_addr = 0;
    t->deadline_ms = now + (unsigned long long)ms;
    if (t->deadline_ms == 0) {
        t->deadline_ms = 1;
    }
    t->timed_out = 0;
    ut_schedule();
    t->timed_out = 0;
    t->deadline_ms = 0;
    return 0;
}

#else /* !__aarch64__ */

int oa_uthread_gettid(void) {
    long rc = mk_gettid();
    return rc > 0 ? (int)rc : 1;
}

long oa_uthread_clone(int flags, void (*entry)(void *), void *arg,
                      void *stack_top, unsigned long tls) {
    (void)flags;
    (void)entry;
    (void)arg;
    (void)stack_top;
    (void)tls;
    return -95;
}

long oa_uthread_futex_wait(void *uaddr, unsigned int value) {
    (void)uaddr;
    (void)value;
    return -95;
}

long oa_uthread_futex_wait_timeout(void *uaddr, unsigned int value,
                                   unsigned long timeout_ms) {
    (void)uaddr;
    (void)value;
    (void)timeout_ms;
    return -95;
}

long oa_uthread_futex_wake(void *uaddr, int count) {
    (void)uaddr;
    (void)count;
    return -95;
}

long oa_uthread_set_tls(unsigned long tls) {
    return mk_set_tls(tls);
}

unsigned long oa_uthread_get_tls(void) {
    return (unsigned long)mk_get_tls();
}

void oa_uthread_reset(void) {
}

int oa_uthread_is_worker(void) {
    return 0;
}

void oa_uthread_exit(void) {
    mk_exit(0);
    for (;;) {
    }
}

long oa_uthread_sleep_ms(unsigned long ms) {
    if (ms == 0) {
        mk_yield();
        return 0;
    }
    mk_sleep(ms);
    return 0;
}

#endif
