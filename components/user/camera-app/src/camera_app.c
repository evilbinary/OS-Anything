/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-CAM serial shell application.  Commands are line based over UART0:
 *   help / ps / info / snap / colorbar
 *   mount / sdinfo / pwd / cd / ls / cat / write / mkdir / rm / save
 */

#include <stdint.h>

#include "block.h"
#include "camera.h"
#include "fat32.h"
#include "process.h"
#include "sd_esp32.h"
#include "serial.h"
#include "string.h"

#define LINE_MAX 128
#define MAX_ARGS 8
#define PATH_MAX_LEN 160

static char s_line[LINE_MAX];
static unsigned int s_line_len;
static int s_ignore_lf;
static char s_cwd[128] = "/";
static int s_sd_dev = -1;
static int s_fat_ready;
static unsigned char s_shell_stack[12288] __attribute__((aligned(16)));

static int streq_ci(const char *a, const char *b) {
    while (*a && *b) {
        char ca = *a++;
        char cb = *b++;
        if (ca >= 'A' && ca <= 'Z') {
            ca = (char)(ca + ('a' - 'A'));
        }
        if (cb >= 'A' && cb <= 'Z') {
            cb = (char)(cb + ('a' - 'A'));
        }
        if (ca != cb) {
            return 0;
        }
    }
    return *a == '\0' && *b == '\0';
}

static void prompt(void) {
    serial_puts("oa> ");
}

static void shell_error(const char *message) {
    serial_puts("err: ");
    serial_puts(message);
    serial_putc('\n');
}

static void print_rc_error(const char *what, int rc) {
    serial_puts("err: ");
    serial_puts(what);
    serial_puts(" rc=");
    serial_putu((unsigned long long)(rc < 0 ? -rc : rc));
    serial_putc('\n');
}

static const char *process_state_name(int state) {
    if (state == 1) {
        return "RUN";
    }
    if (state == 2) {
        return "BLOCK";
    }
    if (state == 3) {
        return "DEAD";
    }
    if (state == 4) {
        return "STOP";
    }
    return "?";
}

static void cmd_ps(void) {
    serial_puts("PID STATE CPU TICKS MEM NAME\n");
    oa_pid_t pid = process_first();
    while (pid > 0) {
        oa_process_info_t info;
        if (process_info(pid, &info) == 0) {
            serial_putu((unsigned long long)info.pid);
            serial_putc(' ');
            serial_puts(process_state_name(info.state));
            serial_putc(' ');
            serial_putu((unsigned long long)(info.cpu >= 0 ? info.cpu : 0));
            serial_putc(' ');
            serial_putu(info.cpu_ticks);
            serial_putc(' ');
            serial_putu((unsigned long long)info.mem_bytes);
            serial_putc(' ');
            serial_puts(info.name);
            serial_putc('\n');
        }
        pid = process_next(pid);
    }
}

static int tokenize(char *line, char **argv, int max_args) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
    }
    return argc;
}

/* ---------------- camera commands ---------------- */

static void emit_base64(const uint8_t *data, size_t len) {
    static const char table[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    unsigned int col = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) {
            v |= (uint32_t)data[i + 1] << 8;
        }
        if (i + 2 < len) {
            v |= (uint32_t)data[i + 2];
        }
        char out[4];
        out[0] = table[(v >> 18) & 0x3f];
        out[1] = table[(v >> 12) & 0x3f];
        out[2] = (i + 1 < len) ? table[(v >> 6) & 0x3f] : '=';
        out[3] = (i + 2 < len) ? table[v & 0x3f] : '=';
        for (int j = 0; j < 4; j++) {
            serial_putc(out[j]);
        }
        col += 4;
        if (col >= 76) {
            serial_putc('\n');
            col = 0;
        }
    }
    if (col != 0) {
        serial_putc('\n');
    }
}

static int camera_capture_logged(const char **error) {
    int rc = camera_ov2640_capture();
    if (rc == 0) {
        return 0;
    }
    if (rc == -1) {
        *error = "camera not ready";
    } else if (rc == -2) {
        *error = "vsync timeout";
    } else if (rc == -3) {
        *error = "capture timeout";
    } else if (rc == -4) {
        *error = "empty frame";
    } else if (rc == -5) {
        *error = "no jpeg markers";
    } else {
        *error = "capture failed";
    }
    return rc;
}

static void cmd_snap(void) {
    serial_puts("[camera] capture begin\n");
    const char *error = "capture failed";
    int rc = camera_capture_logged(&error);
    if (rc != 0) {
        serial_puts("[camera] ");
        serial_puts(error);
        if (rc != -1) {
            serial_puts(" rc=");
            serial_putu((unsigned long long)(-rc));
        }
        serial_putc('\n');
        return;
    }
    size_t len = 0;
    const uint8_t *buf = camera_ov2640_framebuffer(&len);
    if (!buf || len == 0) {
        serial_puts("[camera] empty frame\n");
        return;
    }
    serial_puts("[camera] jpeg begin size=");
    serial_putu((unsigned long long)len);
    serial_putc('\n');
    emit_base64(buf, len);
    serial_puts("[camera] jpeg end\n");
}

static void cmd_info(void) {
    camera_status_t st;
    camera_ov2640_status(&st);
    serial_puts("ready=");
    serial_putu((unsigned long long)st.ready);
    serial_puts(" pid=0x");
    serial_puthex((unsigned long long)st.sensor_pid);
    serial_puts(" size=");
    serial_putu((unsigned long long)st.width);
    serial_putc('x');
    serial_putu((unsigned long long)st.height);
    serial_puts(" last_jpeg=");
    serial_putu((unsigned long long)st.jpeg_size);
    serial_putc('\n');
}

/* ---------------- SD / FAT32 helpers ---------------- */

static void print_sd_info(void) {
    unsigned long long sectors = block_capacity(s_sd_dev);
    serial_puts("sd: mounted sectors=");
    serial_putu(sectors);
    serial_puts(" size_mb=");
    serial_putu((sectors * 512ULL) / (1024ULL * 1024ULL));
    serial_putc('\n');
}

static int sd_ensure_mounted(int verbose) {
    if (s_fat_ready) {
        if (verbose) {
            print_sd_info();
        }
        return 0;
    }
    if (s_sd_dev < 0) {
        int dev = block_open(0);
        if (dev < 0) {
            if (verbose) {
                serial_puts("err: sd card init failed rc=");
                serial_putu((unsigned long long)(-dev));
                serial_puts(" last=");
                serial_putu((unsigned long long)(-sd_esp32_last_error()));
                serial_putc('\n');
            }
            return dev;
        }
        s_sd_dev = dev;
    }
    int rc = fat32_mount(s_sd_dev);
    if (rc < 0) {
        if (verbose) {
            print_rc_error("fat32 mount failed", rc);
        }
        return rc;
    }
    s_fat_ready = 1;
    if (verbose) {
        print_sd_info();
    }
    return 0;
}

static int normalize_path(const char *in, char *out, unsigned long out_len) {
    const char *seg[16];
    unsigned int slen[16];
    int n = 0;
    const char *p = in;
    while (*p) {
        while (*p == '/') {
            p++;
        }
        if (!*p) {
            break;
        }
        const char *s = p;
        while (*p && *p != '/') {
            p++;
        }
        unsigned int len = (unsigned int)(p - s);
        if (len == 1 && s[0] == '.') {
            continue;
        }
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (n > 0) {
                n--;
            }
            continue;
        }
        if (n >= 16) {
            return -36;
        }
        seg[n] = s;
        slen[n] = len;
        n++;
    }
    if (out_len < 2) {
        return -36;
    }
    unsigned long o = 0;
    out[o++] = '/';
    for (int i = 0; i < n; i++) {
        unsigned long need = (o > 1 ? 1UL : 0UL) + slen[i];
        if (o + need + 1 > out_len) {
            return -36;
        }
        if (o > 1) {
            out[o++] = '/';
        }
        for (unsigned int j = 0; j < slen[i]; j++) {
            out[o++] = seg[i][j];
        }
    }
    out[o] = 0;
    return 0;
}

static int resolve_path(const char *arg, char *out, unsigned long out_len) {
    if (!arg || !arg[0]) {
        return normalize_path(s_cwd, out, out_len);
    }
    if (arg[0] == '/') {
        return normalize_path(arg, out, out_len);
    }
    char combined[PATH_MAX_LEN * 2];
    unsigned long cwd_len = strlen(s_cwd);
    unsigned long arg_len = strlen(arg);
    if (cwd_len + 1 + arg_len >= sizeof(combined)) {
        return -36;
    }
    for (unsigned long i = 0; i < cwd_len; i++) {
        combined[i] = s_cwd[i];
    }
    combined[cwd_len] = '/';
    for (unsigned long i = 0; i < arg_len; i++) {
        combined[cwd_len + 1 + i] = arg[i];
    }
    combined[cwd_len + 1 + arg_len] = 0;
    return normalize_path(combined, out, out_len);
}

static int split_parent(const char *path, int *parent, char *name,
                        unsigned long name_len) {
    unsigned long len = strlen(path);
    if (len <= 1 || path[0] != '/') {
        return -22;
    }
    long slash = -1;
    for (unsigned long i = 0; i < len; i++) {
        if (path[i] == '/') {
            slash = (long)i;
        }
    }
    if (slash < 0) {
        return -22;
    }
    const char *leaf = path + slash + 1;
    unsigned long leaf_len = strlen(leaf);
    if (leaf_len == 0 || leaf_len + 1 > name_len) {
        return -36;
    }
    for (unsigned long i = 0; i <= leaf_len; i++) {
        name[i] = leaf[i];
    }
    char parent_path[PATH_MAX_LEN];
    if (slash == 0) {
        parent_path[0] = '/';
        parent_path[1] = 0;
    } else {
        if ((unsigned long)slash >= sizeof(parent_path)) {
            return -36;
        }
        for (long i = 0; i < slash; i++) {
            parent_path[i] = path[i];
        }
        parent_path[slash] = 0;
    }
    int handle = fat32_lookup(parent_path);
    if (handle < 0) {
        return handle;
    }
    oa_fat32_stat_t st;
    if (fat32_stat(handle, &st) == 0 && st.type != OA_FAT32_TYPE_DIR) {
        return -20;
    }
    *parent = handle;
    return 0;
}

static void cmd_mount(void) {
    if (sd_ensure_mounted(0) == 0) {
        print_sd_info();
    } else {
        (void)sd_ensure_mounted(1);
    }
}

static void cmd_pwd(void) {
    serial_puts(s_cwd);
    serial_putc('\n');
}

static void cmd_cd(int argc, char **argv) {
    if (argc < 2) {
        shell_error("usage: cd <dir>");
        return;
    }
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    char path[PATH_MAX_LEN];
    int rc = resolve_path(argv[1], path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    int handle = fat32_lookup(path);
    if (handle < 0) {
        print_rc_error("not found", handle);
        return;
    }
    oa_fat32_stat_t st;
    if (fat32_stat(handle, &st) != 0 || st.type != OA_FAT32_TYPE_DIR) {
        shell_error("not a directory");
        return;
    }
    if (strlen(path) >= sizeof(s_cwd)) {
        shell_error("path too long");
        return;
    }
    strcpy(s_cwd, path);
}

static void cmd_ls(int argc, char **argv) {
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    const char *target = argc >= 2 ? argv[1] : s_cwd;
    char path[PATH_MAX_LEN];
    int rc = resolve_path(target, path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    int handle = fat32_lookup(path);
    if (handle < 0) {
        print_rc_error("not found", handle);
        return;
    }
    oa_fat32_stat_t st;
    if (fat32_stat(handle, &st) != 0) {
        shell_error("stat failed");
        return;
    }
    if (st.type != OA_FAT32_TYPE_DIR) {
        serial_puts("- ");
        serial_putu((unsigned long long)st.size);
        serial_putc(' ');
        serial_puts(path);
        serial_putc('\n');
        return;
    }
    unsigned long index = 0;
    oa_fat32_dirent_t de;
    for (;;) {
        long n = fat32_readdir(handle, index, &de);
        if (n <= 0) {
            if (n < 0) {
                print_rc_error("readdir failed", (int)n);
            }
            break;
        }
        index++;
        if (strcmp(de.name, ".") == 0 || strcmp(de.name, "..") == 0) {
            continue;
        }
        char child[PATH_MAX_LEN];
        unsigned long plen = strlen(path);
        unsigned long nlen = strlen(de.name);
        int is_root = plen == 1 && path[0] == '/';
        if (plen + (is_root ? 0UL : 1UL) + nlen + 1 > sizeof(child)) {
            continue;
        }
        unsigned long o = 0;
        for (unsigned long i = 0; i < plen; i++) {
            child[o++] = path[i];
        }
        if (!is_root) {
            child[o++] = '/';
        }
        for (unsigned long i = 0; i < nlen; i++) {
            child[o++] = de.name[i];
        }
        child[o] = 0;
        unsigned int size = 0;
        int child_handle = fat32_lookup(child);
        if (child_handle >= 0) {
            oa_fat32_stat_t cst;
            if (fat32_stat(child_handle, &cst) == 0) {
                size = cst.size;
            }
        }
        serial_putc(de.type == OA_FAT32_TYPE_DIR ? 'd' : '-');
        serial_putc(' ');
        serial_putu((unsigned long long)size);
        serial_putc(' ');
        serial_puts(de.name);
        serial_putc('\n');
        if (index > 256UL) {
            serial_puts("...\n");
            break;
        }
    }
}

static void cmd_cat(int argc, char **argv) {
    if (argc < 2) {
        shell_error("usage: cat <file>");
        return;
    }
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    char path[PATH_MAX_LEN];
    int rc = resolve_path(argv[1], path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    int handle = fat32_lookup(path);
    if (handle < 0) {
        print_rc_error("not found", handle);
        return;
    }
    oa_fat32_stat_t st;
    if (fat32_stat(handle, &st) != 0) {
        shell_error("stat failed");
        return;
    }
    if (st.type == OA_FAT32_TYPE_DIR) {
        shell_error("is a directory");
        return;
    }
    unsigned char buf[128];
    unsigned long offset = 0;
    char last = '\n';
    while (offset < st.size) {
        unsigned long len = st.size - offset;
        if (len > sizeof(buf)) {
            len = sizeof(buf);
        }
        long n = fat32_read(handle, offset, buf, len);
        if (n <= 0) {
            if (n < 0) {
                print_rc_error("read failed", (int)n);
            }
            break;
        }
        serial_write((const char *)buf, (unsigned long)n);
        last = (char)buf[n - 1];
        offset += (unsigned long)n;
    }
    if (last != '\n') {
        serial_putc('\n');
    }
}

static void cmd_write(int argc, char **argv) {
    if (argc < 2) {
        shell_error("usage: write <file> <text>");
        return;
    }
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    char path[PATH_MAX_LEN];
    int rc = resolve_path(argv[1], path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    char text[LINE_MAX];
    unsigned long tlen = 0;
    for (int i = 2; i < argc; i++) {
        if (i > 2) {
            if (tlen + 1 < sizeof(text)) {
                text[tlen++] = ' ';
            }
        }
        unsigned long alen = strlen(argv[i]);
        for (unsigned long j = 0; j < alen && tlen + 1 < sizeof(text); j++) {
            text[tlen++] = argv[i][j];
        }
    }
    text[tlen] = 0;

    int parent = -1;
    char name[OA_FAT32_NAME_MAX + 1];
    rc = split_parent(path, &parent, name, sizeof(name));
    if (rc < 0) {
        print_rc_error("bad file path", rc);
        return;
    }
    int handle = fat32_lookup(path);
    if (handle < 0) {
        handle = fat32_create_file(parent, name);
        if (handle < 0) {
            print_rc_error("create failed", handle);
            return;
        }
    } else {
        oa_fat32_stat_t st;
        if (fat32_stat(handle, &st) == 0 && st.type == OA_FAT32_TYPE_DIR) {
            shell_error("is a directory");
            return;
        }
        rc = fat32_truncate(handle, 0);
        if (rc < 0) {
            print_rc_error("truncate failed", rc);
            return;
        }
    }
    if (tlen > 0) {
        long w = fat32_write(handle, 0, text, tlen);
        if (w < 0 || (unsigned long)w != tlen) {
            print_rc_error("write failed", w < 0 ? (int)w : -5);
            return;
        }
    }
    rc = fat32_sync(handle);
    if (rc < 0) {
        print_rc_error("sync failed", rc);
        return;
    }
    serial_puts("write: ");
    serial_puts(path);
    serial_putc(' ');
    serial_putu((unsigned long long)tlen);
    serial_puts(" bytes\n");
}

static void cmd_mkdir(int argc, char **argv) {
    if (argc < 2) {
        shell_error("usage: mkdir <dir>");
        return;
    }
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    char path[PATH_MAX_LEN];
    int rc = resolve_path(argv[1], path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    int parent = -1;
    char name[OA_FAT32_NAME_MAX + 1];
    rc = split_parent(path, &parent, name, sizeof(name));
    if (rc < 0) {
        print_rc_error("bad dir path", rc);
        return;
    }
    int handle = fat32_mkdir(parent, name);
    if (handle < 0) {
        print_rc_error("mkdir failed", handle);
        return;
    }
    rc = fat32_sync(handle);
    if (rc < 0) {
        print_rc_error("sync failed", rc);
        return;
    }
    serial_puts("mkdir: ");
    serial_puts(path);
    serial_putc('\n');
}

static void cmd_rm(int argc, char **argv) {
    if (argc < 2) {
        shell_error("usage: rm <path>");
        return;
    }
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    char path[PATH_MAX_LEN];
    int rc = resolve_path(argv[1], path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    int handle = fat32_lookup(path);
    if (handle < 0) {
        print_rc_error("not found", handle);
        return;
    }
    oa_fat32_stat_t st;
    if (fat32_stat(handle, &st) != 0) {
        shell_error("stat failed");
        return;
    }
    int parent = -1;
    char name[OA_FAT32_NAME_MAX + 1];
    rc = split_parent(path, &parent, name, sizeof(name));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    if (st.type == OA_FAT32_TYPE_DIR) {
        rc = fat32_rmdir(parent, name);
    } else {
        rc = fat32_unlink(parent, name);
    }
    if (rc < 0) {
        print_rc_error("rm failed", rc);
        return;
    }
    serial_puts("rm: ");
    serial_puts(path);
    serial_putc('\n');
}

static void cmd_save(int argc, char **argv) {
    if (argc < 2) {
        shell_error("usage: save <file>");
        return;
    }
    if (sd_ensure_mounted(0) != 0) {
        return;
    }
    char path[PATH_MAX_LEN];
    int rc = resolve_path(argv[1], path, sizeof(path));
    if (rc < 0) {
        print_rc_error("bad path", rc);
        return;
    }
    const char *error = "capture failed";
    rc = camera_capture_logged(&error);
    if (rc != 0) {
        serial_puts("[camera] ");
        serial_puts(error);
        serial_putc('\n');
        return;
    }
    size_t len = 0;
    const uint8_t *buf = camera_ov2640_framebuffer(&len);
    if (!buf || len == 0) {
        serial_puts("[camera] empty frame\n");
        return;
    }
    int parent = -1;
    char name[OA_FAT32_NAME_MAX + 1];
    rc = split_parent(path, &parent, name, sizeof(name));
    if (rc < 0) {
        print_rc_error("bad file path", rc);
        return;
    }
    int handle = fat32_lookup(path);
    if (handle < 0) {
        handle = fat32_create_file(parent, name);
        if (handle < 0) {
            print_rc_error("create failed", handle);
            return;
        }
    } else {
        rc = fat32_truncate(handle, 0);
        if (rc < 0) {
            print_rc_error("truncate failed", rc);
            return;
        }
    }
    long w = fat32_write(handle, 0, buf, (unsigned long)len);
    if (w < 0 || (unsigned long)w != (unsigned long)len) {
        print_rc_error("write failed", w < 0 ? (int)w : -5);
        return;
    }
    rc = fat32_sync(handle);
    if (rc < 0) {
        print_rc_error("sync failed", rc);
        return;
    }
    serial_puts("saved: ");
    serial_puts(path);
    serial_putc(' ');
    serial_putu((unsigned long long)len);
    serial_puts(" bytes\n");
}

/* ---------------- shell ---------------- */

static void execute(void) {
    serial_putc('\n');
    s_line[s_line_len] = '\0';
    char *argv[MAX_ARGS];
    int argc = tokenize(s_line, argv, MAX_ARGS);
    if (argc > 0) {
        if (streq_ci(argv[0], "help") || streq_ci(argv[0], "?")) {
            serial_puts("commands:\n"
                        "  help\n"
                        "  ps\n"
                        "  info\n"
                        "  snap\n"
                        "  colorbar on|off\n"
                        "  mount | sdinfo\n"
                        "  pwd\n"
                        "  cd <dir>\n"
                        "  ls [path]\n"
                        "  cat <file>\n"
                        "  write <file> <text>\n"
                        "  mkdir <dir>\n"
                        "  rm <path>\n"
                        "  save <file>\n");
        } else if (streq_ci(argv[0], "snap") ||
                   streq_ci(argv[0], "capture")) {
            cmd_snap();
        } else if (streq_ci(argv[0], "info")) {
            cmd_info();
        } else if (streq_ci(argv[0], "colorbar")) {
            int on = argc >= 2 && streq_ci(argv[1], "on");
            if (camera_ov2640_set_colorbar(on) == 0) {
                serial_puts("colorbar: ");
                serial_puts(on ? "on\n" : "off\n");
            } else {
                serial_puts("err: colorbar failed\n");
            }
        } else if (streq_ci(argv[0], "ps")) {
            cmd_ps();
        } else if (streq_ci(argv[0], "mount") ||
                   streq_ci(argv[0], "sdinfo") ||
                   streq_ci(argv[0], "sd")) {
            cmd_mount();
        } else if (streq_ci(argv[0], "pwd")) {
            cmd_pwd();
        } else if (streq_ci(argv[0], "cd")) {
            cmd_cd(argc, argv);
        } else if (streq_ci(argv[0], "ls") || streq_ci(argv[0], "dir")) {
            cmd_ls(argc, argv);
        } else if (streq_ci(argv[0], "cat") || streq_ci(argv[0], "read")) {
            cmd_cat(argc, argv);
        } else if (streq_ci(argv[0], "write") || streq_ci(argv[0], "echo")) {
            cmd_write(argc, argv);
        } else if (streq_ci(argv[0], "mkdir")) {
            cmd_mkdir(argc, argv);
        } else if (streq_ci(argv[0], "rm") || streq_ci(argv[0], "del")) {
            cmd_rm(argc, argv);
        } else if (streq_ci(argv[0], "save")) {
            cmd_save(argc, argv);
        } else {
            shell_error("unknown command (type help)");
        }
    }
    s_line_len = 0;
    prompt();
}

static void feed(int c) {
    if (c == '\r') {
        s_ignore_lf = 1;
        execute();
        return;
    }
    if (c == '\n') {
        if (s_ignore_lf) {
            s_ignore_lf = 0;
            return;
        }
        execute();
        return;
    }
    s_ignore_lf = 0;
    if (c == '\b' || c == 127) {
        if (s_line_len > 0) {
            s_line_len--;
            serial_puts("\b \b");
        }
        return;
    }
    if (c < 32 || c > 126) {
        return;
    }
    if (s_line_len + 1U < LINE_MAX) {
        s_line[s_line_len++] = (char)c;
        serial_putc((char)c);
    }
}

static void camera_shell_entry(void *arg) {
    (void)arg;
    serial_puts("[camera] app online\n");
    s_line_len = 0;
    s_ignore_lf = 0;
    if (sd_ensure_mounted(0) == 0) {
        serial_puts("[camera] sd: mounted sectors=");
        serial_putu(block_capacity(s_sd_dev));
        serial_puts(" size_mb=");
        serial_putu((block_capacity(s_sd_dev) * 512ULL) /
                    (1024ULL * 1024ULL));
        serial_putc('\n');
    } else {
        serial_puts("[camera] sd: not available\n");
    }
    prompt();
    for (;;) {
        int c = serial_getc();
        if (c >= 0) {
            feed(c);
        }
    }
}

int oa_app_start(void) {
    int pid = oa_process_spawn("shell", camera_shell_entry, 0, s_shell_stack,
                               sizeof(s_shell_stack));
    if (pid <= 0) {
        serial_puts("[camera] proc spawn failed\n");
        return -1;
    }
    serial_puts("[camera] proc spawn shell pid=");
    serial_putu((unsigned long long)pid);
    serial_putc('\n');
    return 0;
}
