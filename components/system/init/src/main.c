/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-12
 */

#include "runtime.h"
#include "service_client.h"
#include "fs.h"
#include "fs_bulk.h"
#include "libuser.h"

#include <string.h>

#if defined(__has_include)
#if __has_include("oa_startup.generated.h")
#include "oa_startup.generated.h"
#define OA_INIT_HAS_STARTUP_CONFIG 1
#endif
#endif

#ifndef OA_INIT_HAS_STARTUP_CONFIG
typedef struct {
    const char *name;
    int cpu;
} oa_startup_app_t;

static const oa_startup_app_t g_oa_startup_apps[] = {
    {"service", -1},
    {"console", -1},
    {"clock", -1},
    {"vfs", -1},
    {"worker", 1},
    {"shell", 1},
    {"captest", -1},
};
#define OA_STARTUP_APP_COUNT 7
#endif

static int same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

#define INIT_MAX_CPUS 64

typedef struct {
    int count;
    int cursor;
    unsigned int load[INIT_MAX_CPUS];
} startup_balance_t;

static void startup_balance_init(startup_balance_t *b, long cpu_count) {
    b->count = cpu_count > INIT_MAX_CPUS ? INIT_MAX_CPUS : (int)cpu_count;
    if (b->count < 1) {
        b->count = 1;
    }
    b->cursor = 0;
    for (int i = 0; i < INIT_MAX_CPUS; i++) {
        b->load[i] = 0;
    }
    /* Reserve explicitly pinned apps first so automatic placement sees the
     * real per-CPU load caused by CPU3 touch, CPU2 wlan, etc. */
    for (unsigned long i = 0; i < OA_STARTUP_APP_COUNT; i++) {
        const oa_startup_app_t *app = &g_oa_startup_apps[i];
        if (!app->name || !app->name[0]) {
            continue;
        }
        if (app->cpu >= 0 && app->cpu < b->count) {
            b->load[app->cpu]++;
        }
    }
}

static int startup_pick_cpu(startup_balance_t *b,
                            const oa_startup_app_t *app) {
    if (app->cpu >= 0) {
        return app->cpu < b->count ? app->cpu : 0;
    }
    int best = 0;
    unsigned int best_load = ~0u;
    for (int i = 0; i < b->count; i++) {
        int cpu = (b->cursor + i) % b->count;
        if (b->load[cpu] < best_load) {
            best_load = b->load[cpu];
            best = cpu;
        }
    }
    b->load[best]++;
    b->cursor = (best + 1) % b->count;
    return best;
}

static void startup_bind_cpu(long pid, const oa_startup_app_t *app,
                             startup_balance_t *balance, long cpu_count) {
    if (pid <= 0 || cpu_count <= 1) {
        return;
    }
    int cpu = startup_pick_cpu(balance, app);
    if (cpu >= 0 && cpu < cpu_count) {
        (void)rt_set_affinity((int)pid, cpu);
    }
}

static int service_ready(const char *name) {
    for (int i = 0; i < 500; i++) {
        int ep = 0;
        int version = 0;
        if (oa_service_lookup(name, 1, &ep, &version) == 0) {
            return ep;
        }
        rt_sleep(20);
    }
    return -1;
}

#define INIT_APP_MAX (48UL * 1024UL * 1024UL)
#define INIT_APP_CHUNK (64UL * 1024UL)

static unsigned char g_app_chunk[INIT_APP_CHUNK];

static long spawn_app_file(const char *name) {
    char path[64];
    unsigned long n = 0;
    const char prefix[] = "/bin/";
    while (prefix[n] && n + 1 < sizeof(path)) {
        path[n] = prefix[n];
        n++;
    }
    for (unsigned long i = 0; name[i] && n + 1 < sizeof(path); i++) {
        path[n++] = name[i];
    }
    path[n] = 0;
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    long rc = rt_exec_image_begin(INIT_APP_MAX, name);
    if (rc < 0) {
        (void)fs_close((int)fd);
        return rc;
    }
    unsigned long total = 0;
    while (total < INIT_APP_MAX) {
        unsigned long want = INIT_APP_MAX - total;
        if (want > INIT_APP_CHUNK) {
            want = INIT_APP_CHUNK;
        }
        long got = fs_bulk_read((int)fd, g_app_chunk, want);
        if (got < 0) {
            rc = got;
            break;
        }
        if (got == 0) {
            break;
        }
        long written =
            rt_exec_image_write(g_app_chunk, (unsigned long)got);
        if (written < 0) {
            rc = written;
            break;
        }
        total += (unsigned long)got;
    }
    (void)fs_close((int)fd);
    if (rc < 0) {
        return rc;
    }
    if (total == 0) {
        return -22;
    }
    return rt_exec_image_commit();
}

int main(void) {
    long vfs_pid = -1;
    long shell_pid = -1;
    long cpu_count = rt_cpu_count();
    startup_balance_t balance;
    startup_balance_init(&balance, cpu_count);
    unsigned long started = 0;
    for (unsigned long i = 0; i < OA_STARTUP_APP_COUNT; i++) {
        const oa_startup_app_t *app = &g_oa_startup_apps[i];
        if (!app->name || !app->name[0]) {
            continue;
        }
        long pid = rt_spawn(app->name);
        if (pid > 0) {
            started |= 1UL << i;
            startup_bind_cpu(pid, app, &balance, cpu_count);
            if (same(app->name, "vfs")) {
                vfs_pid = pid;
            } else if (same(app->name, "shell")) {
                shell_pid = pid;
            }
        }
    }

    long vfs_ready = service_ready("vfs");
    if (vfs_pid < 0 && vfs_ready > 0) {
        vfs_pid = 0;
    }
    if (vfs_ready > 0) {
        for (unsigned long i = 0; i < OA_STARTUP_APP_COUNT; i++) {
            if (started & (1UL << i)) {
                continue;
            }
            const oa_startup_app_t *app = &g_oa_startup_apps[i];
            if (!app->name || !app->name[0]) {
                continue;
            }
            long pid = spawn_app_file(app->name);
            if (pid > 0) {
                startup_bind_cpu(pid, app, &balance, cpu_count);
                if (same(app->name, "shell")) {
                    shell_pid = pid;
                }
            }
        }
    }

    rt_console_puts("[init] microkernel service manager\n");
    rt_console_puts("[init] console ipc online\n");

    long ticks = rt_clock_rpc(OA_IPC_OP_CLOCK_GET, 0);
    rt_console_puts("[init] clock ticks ");
    oa_put_num((unsigned long)ticks);
    rt_console_puts("\n");

    rt_sleep(100);
    rt_console_puts("[init] clock sleep ok\n");

    rt_console_puts("[init] ipc call/reply ok\n");

    if (vfs_pid < 0 || shell_pid < 0 ||
        service_ready("console") < 0 || service_ready("clock") < 0 ||
        service_ready("vfs") < 0) {
        rt_console_puts("[init] service wait failed\n");
        rt_exit(1);
    }
    rt_console_puts("[init] services ready\n");
    {
        char line[256];
        unsigned long pos = 0;
        const char *keys[] = {
            "[init] online=", " start=", " on_rc=", " target=",
            " mpidr=", " cpu=", " aff0=", " aff1=", " id1=", " on1=",
            " st1=", " st2=", " st3=",
        };
        int which[] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9,
                       10, 11, 12};
        for (unsigned long i = 0;
             i < sizeof(which) / sizeof(which[0]); i++) {
            const char *k = keys[i];
            long v = rt_smp_debug(which[i]);
            int neg = v < 0;
            unsigned long u = neg ? (unsigned long)(-v) : (unsigned long)v;
            char num[24];
            int n = 0;
            while (k[0] && pos < sizeof(line) - 1) {
                line[pos++] = *k++;
            }
            if (neg && pos < sizeof(line) - 1) {
                line[pos++] = '-';
            }
            if (u == 0) {
                num[n++] = '0';
            } else {
                while (u > 0 && n < (int)sizeof(num)) {
                    num[n++] = (char)('0' + u % 10);
                    u /= 10;
                }
            }
            while (n > 0 && pos < sizeof(line) - 1) {
                line[pos++] = num[--n];
            }
        }
        if (pos < sizeof(line) - 1) {
            line[pos++] = '\n';
        }
        line[pos] = 0;
        rt_console_puts(line);
    }
    rt_console_puts("[init] starting shell\n");
    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_IPC_OP_SHELL_START;
    rt_ipc_call(OA_EP_SHELL, &msg);
    rt_exit(0);
    return 0;
}
