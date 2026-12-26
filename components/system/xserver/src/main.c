/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-20
 *
 * EL0 xserver service process.  The window manager/rendering/IPC logic lives
 * in services/xserver; this entry owns the process, registers the xserver
 * service endpoint and runs the receive/reply + poll loop.
 */

#include "mk.h"
#include "libuser.h"
#include "runtime_user.h"
#include "xserver_service.h"

static unsigned char g_xserver_arena[512 * 1024];
static oa_runtime_t g_xserver_runtime;
static oa_runtime_table_t g_xserver_caps;

static oa_u64_t xserver_now_ns(void *ctx) {
    (void)ctx;
    long ms = oa_clock_ms();
    if (ms < 0) {
        ms = 0;
    }
    return (oa_u64_t)(unsigned long long)ms * 1000000ULL;
}

static __attribute__((noinline)) unsigned long long xs_main_ns(void) {
#if defined(__aarch64__)
    unsigned long long cnt = 0, freq = 0;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(cnt));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq) {
        return (cnt / freq) * 1000000000ULL +
               ((cnt % freq) * 1000000000ULL) / freq;
    }
#endif
    return 0;
}

int main(void) {
    runtime_user_config_t config = {
        .arena = g_xserver_arena,
        .arena_size = sizeof(g_xserver_arena),
        .now_ns = xserver_now_ns,
        .time_ctx = 0,
    };
    if (runtime_user_init(&g_xserver_runtime, &g_xserver_caps, &config) != OA_OK) {
        mk_console_puts("[xserver] runtime init failed\n");
        return 1;
    }
    (void)xserver_service_init();
    if (mk_service_register("xserver", 1, MK_EP_XSERVER) < 0) {
        /* Clients call the granted endpoint directly; registry failure is
         * non-fatal on a profile without a service manager. */
    }
    mk_console_puts("[xserver] xserver online\n");
    unsigned long long p_loops = 0, p_msgs = 0, p_recv = 0, p_poll = 0;
    unsigned long long p_sleep = 0, p_last = xs_main_ns();
    for (;;) {
        unsigned long long t0 = xs_main_ns();
        unsigned int got = 0;
        mk_msg_t msg;
        while (mk_ipc_try_recv(MK_EP_XSERVER, &msg) == 0) {
            (void)xserver_service_handle(&msg);
            msg.label = MK_OP_REPLY;
            mk_ipc_reply(&msg);
            got++;
        }
        unsigned long long t1 = xs_main_ns();
        int active = xserver_service_poll();
        unsigned long long t2 = xs_main_ns();
        /* Idle at 200 Hz; while pointer input is active poll at 1000 Hz. */
        mk_sleep_ticks(active ? 1 : 5);
        unsigned long long t3 = xs_main_ns();
        p_loops++;
        p_msgs += got;
        p_recv += t1 - t0;
        p_poll += t2 - t1;
        p_sleep += t3 - t2;
        if (t3 - p_last >= 1000000000ULL &&
            (p_msgs > 0 || active || p_loops > 50)) {
            char line[192];
            oa_snprintf(line, sizeof(line),
                        "[xs] loop n=%llu msg=%llu recv=%lluus poll=%lluus "
                        "sleep=%lluus\n",
                        p_loops, p_msgs,
                        p_loops ? (p_recv / p_loops) / 1000ULL : 0ULL,
                        p_loops ? (p_poll / p_loops) / 1000ULL : 0ULL,
                        p_loops ? (p_sleep / p_loops) / 1000ULL : 0ULL);
            oa_puts(line);
            p_loops = p_msgs = p_recv = p_poll = p_sleep = 0;
            p_last = t3;
        }
    }
    return 0;
}
