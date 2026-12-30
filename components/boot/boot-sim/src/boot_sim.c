/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-28
 *
 * Host boot entry for the reused kernel-posix.  Only low-level host setup
 * lives here: map simulated user/ELF windows, install the syscall bridge,
 * attach the embedded image filesystem, fill oa_boot_info and call the
 * original kernel_main().
 */

#include "kernel.h"
#include "boot_banner.h"
#include "serial.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#include <sys/mman.h>
#endif

#define SIM_USER_WINDOW_BASE 0x48000000UL
#define SIM_USER_WINDOW_SIZE 0x00800000UL
#define SIM_ELF_WINDOW_BASE 0x51400000UL
#define SIM_ELF_WINDOW_END 0x54000000UL
#define SIM_SYSCALL_BRIDGE_ADDR 0x50FF0000UL
#define SIM_RAM_BASE 0x30000000UL
#define SIM_RAM_SIZE 0x04000000UL

extern const unsigned char sim_disk_work_image[];
extern const unsigned char sim_disk_work_image_end[];
extern const unsigned char sim_disk_interactive_image[];
extern const unsigned char sim_disk_interactive_image_end[];
extern void block_sim_attach(const unsigned char *image, unsigned long size);
extern int block_sim_dump(const char *path);
extern long sim_syscall_enter(unsigned int nr, long a0, long a1, long a2,
                              long a3, long a4, long a5);
#if defined(__APPLE__)
extern int display_sim_host_run(void) __attribute__((weak));
#endif

char vector_table[64];

static const char *g_workload;
static const char *g_disk_out;
static int g_interactive;

#if defined(__has_include)
#if __has_include("oa_sim_verify.h")
#include "oa_sim_verify.h"
#endif
#endif

#ifdef OA_SIM_VERIFY_MARKERS
static const char *const g_smoke_markers[] = OA_SIM_VERIFY_MARKERS;
#define SMOKE_MARKER_COUNT OA_SIM_VERIFY_MARKER_COUNT
#else
static const char *const g_smoke_markers[] = {
    "shell-sim ok",
    "from-shell",
    "argv[1] one",
    "argv[2] two",
    "pipe-args",
    "d demo",
    "shell-smoke done",
};
#define SMOKE_MARKER_COUNT ((int)(sizeof(g_smoke_markers) / sizeof(g_smoke_markers[0])))
#endif

static int map_fixed(void *addr, unsigned long size) {
#ifdef _WIN32
    void *mem = VirtualAlloc(addr, size, MEM_RESERVE | MEM_COMMIT,
                             PAGE_EXECUTE_READWRITE);
    return mem ? 0 : -1;
#else
#ifndef MAP_ANONYMOUS
#ifdef MAP_ANON
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif
    void *mem = mmap(addr, size, PROT_READ | PROT_WRITE | PROT_EXEC,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
    return mem == MAP_FAILED ? -1 : 0;
#endif
}

static int install_syscall_bridge(void) {
    if (map_fixed((void *)(unsigned long)SIM_SYSCALL_BRIDGE_ADDR, 4096) != 0) {
        return -1;
    }
    unsigned char *code = (unsigned char *)(unsigned long)SIM_SYSCALL_BRIDGE_ADDR;
#if defined(__x86_64__) || defined(_M_X64)
    unsigned long long target =
        (unsigned long long)(unsigned long long)(void *)&sim_syscall_enter;
    code[0] = 0x48;
    code[1] = 0xB8;
    for (int i = 0; i < 8; i++) {
        code[2 + i] = (unsigned char)((target >> (i * 8)) & 0xffULL);
    }
    code[10] = 0xFF;
    code[11] = 0xE0;
#elif defined(__aarch64__) || defined(__arm64__)
    unsigned long long target =
        (unsigned long long)(unsigned long long)(void *)&sim_syscall_enter;
    unsigned int ldr = 0x58000050U; /* ldr x16, #8 */
    unsigned int br = 0xD61F0200U;  /* br x16 */
    memcpy(code, &ldr, 4);
    memcpy(code + 4, &br, 4);
    memcpy(code + 8, &target, 8);
#else
#error "unsupported host architecture for syscall bridge"
#endif
#if defined(_WIN32) && (defined(__aarch64__) || defined(_M_ARM64))
    FlushInstructionCache(GetCurrentProcess(), NULL, 0);
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
    __builtin___clear_cache((char *)code, (char *)code + 4096);
#endif
    return 0;
}

static int text_len(const char *s) {
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static int contains_text(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0]) {
        return 0;
    }
    int nlen = text_len(needle);
    for (const char *p = haystack; *p; p++) {
        int i = 0;
        while (i < nlen && p[i] == needle[i]) {
            i++;
        }
        if (i == nlen) {
            return 1;
        }
    }
    return 0;
}

static void boot_exit_report(void) {
    if (!g_workload) {
        return;
    }
    const char *capture = serial_sim_capture_buffer();
    int completed = 0;
    int tasks = 0;
    if (strcmp(g_workload, "shell-smoke") == 0) {
        tasks = SMOKE_MARKER_COUNT;
        for (int i = 0; i < SMOKE_MARKER_COUNT; i++) {
            if (contains_text(capture, g_smoke_markers[i])) {
                completed++;
            }
        }
    }
    printf("{\"ok\":%s,\"workload\":\"%s\",\"seed\":1,"
           "\"tasks\":%d,\"completed\":%d}\n",
           (tasks > 0 && completed == tasks) ? "true" : "false",
           g_workload, tasks, completed);
    fflush(stdout);
}

static void boot_disk_dump(void) {
    if (!g_disk_out) {
        return;
    }
    if (block_sim_dump(g_disk_out) != 0) {
        fprintf(stderr, "[boot-sim] disk dump failed: %s\n", g_disk_out);
    }
}

void sim_kernel_quit(void) {
    exit(0);
}

#if defined(__APPLE__)
static void *sim_kernel_thread(void *arg) {
    kernel_main((const oa_boot_info_t *)arg);
    return 0;
}
#endif

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--workload") == 0 && i + 1 < argc) {
            g_workload = argv[++i];
        } else if (strcmp(argv[i], "--disk-out") == 0 && i + 1 < argc) {
            g_disk_out = argv[++i];
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            i++;
        } else if (strcmp(argv[i], "--json") == 0) {
            /* metrics are always JSON when a workload is active */
        } else if (strcmp(argv[i], "--interactive") == 0 ||
                   strcmp(argv[i], "shell") == 0) {
            g_interactive = 1;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("usage: sim [--interactive] [--workload shell-smoke] "
                   "[--seed N] [--json] [--disk-out FILE]\n");
            return 0;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            return 2;
        }
    }
    if (!g_workload) {
        g_interactive = 1;
    }
    if (g_workload && strcmp(g_workload, "shell-smoke") != 0) {
        printf("{\"ok\":false,\"error\":\"unknown workload\","
               "\"workload\":\"%s\"}\n", g_workload);
        return 2;
    }

    atexit(boot_exit_report);
    atexit(boot_disk_dump);
    serial_sim_capture_reset();
    if (map_fixed((void *)(unsigned long)SIM_USER_WINDOW_BASE,
                  SIM_USER_WINDOW_SIZE) != 0) {
        serial_puts("[boot-sim] user window map failed\n");
        return 1;
    }
    if (map_fixed((void *)(unsigned long)SIM_ELF_WINDOW_BASE,
                  (unsigned long)(SIM_ELF_WINDOW_END - SIM_ELF_WINDOW_BASE)) != 0) {
        serial_puts("[boot-sim] elf window map failed\n");
        return 1;
    }
    if (install_syscall_bridge() != 0) {
        serial_puts("[boot-sim] syscall bridge map failed\n");
        return 1;
    }

    if (g_interactive) {
        block_sim_attach(
            sim_disk_interactive_image,
            (unsigned long)(sim_disk_interactive_image_end -
                            sim_disk_interactive_image));
    } else {
        block_sim_attach(sim_disk_work_image,
                         (unsigned long)(sim_disk_work_image_end -
                                         sim_disk_work_image));
    }

    static oa_mem_region_t g_memmap[1];
    static oa_mem_region_t g_mmu_map[1];
    oa_boot_info_t info;
    memset(&info, 0, sizeof(info));
    g_memmap[0].base = SIM_RAM_BASE;
    g_memmap[0].size = SIM_RAM_SIZE;
    g_memmap[0].type = OA_MEM_USABLE;
    g_mmu_map[0].base = SIM_RAM_BASE;
    g_mmu_map[0].size = SIM_RAM_SIZE;
    g_mmu_map[0].type = OA_MEM_USABLE;
    info.ram_base = SIM_RAM_BASE;
    info.ram_size = SIM_RAM_SIZE;
    info.platform_id = 0x53494d00UL;
    info.memmap.regions = g_memmap;
    info.memmap.count = 1;
    info.mmu_map.regions = g_mmu_map;
    info.mmu_map.count = 1;
    info.smp_start_cpus = 1;
    oa_boot_banner(info.ram_size, 0);
#if defined(__APPLE__)
    /* AppKit requires its window/event loop on the process main thread.
     * In interactive runs, let display-sim own the main thread while the
     * simulated kernel executes on a worker thread. */
    if (!g_workload && display_sim_host_run) {
        pthread_t thread;
        pthread_attr_t attr;
        int have_attr = pthread_attr_init(&attr) == 0;
        if (have_attr) {
            (void)pthread_attr_setstacksize(&attr, 4UL * 1024UL * 1024UL);
        }
        int rc = pthread_create(&thread, have_attr ? &attr : 0,
                                sim_kernel_thread, &info);
        if (have_attr) {
            pthread_attr_destroy(&attr);
        }
        if (rc == 0) {
            (void)display_sim_host_run();
            return 0;
        }
    }
#endif
    kernel_main(&info);
    return 0;
}
