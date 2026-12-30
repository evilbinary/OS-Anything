/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-18
 *
 * EL0 dev HTTP service (similar to YiYiYa's app/cmd/devd.c) built on the
 * lwIP 2.2.1 NO_SYS port and net.v1 raw Ethernet service:
 *
 *   curl -T file http://<ip>:9004/fat/<name>   PUT file atomically (temp + md5 verify + rename)
 *   curl -T file -H 'X-Content-MD5: <hex>' ... PUT with caller-supplied MD5 check
 *   curl       http://<ip>:9004/fat/<name>     GET file
 *   curl       http://<ip>:9004/md5//fat/<name> GET md5/size
 *   curl -X POST -d ps  http://<ip>:9004/run   task list
 *   curl -X POST -d 'ls /fat' http://<ip>:9004/run   list a directory
 *   curl -X POST -d 'cat /fat/BOOTLOG.TXT' http://<ip>:9004/run  read a file
 *   curl -X POST -d 'spawn net-test' http://<ip>:9004/run
 *   curl -X POST -d 'worker a b' http://<ip>:9004/run  run /bin/worker with argv
 *   curl -X POST -d 'kill <pid>'    http://<ip>:9004/run
 *   curl -X POST http://<ip>:9004/reboot       reboot via PSCI
 *   OPTIONS *                                  CORS preflight for browser tools
 *
 * All responses carry permissive CORS headers so the HTML dev client can be
 * opened from file:// or a local server as well as from /fat/dev.html.
 *
 * The VFS service exposes the SD card under /fat and /ext2; HTTP request
 * paths are VFS paths.  Everything runs single-threaded: main() drives
 * tcpip_poll() and pumps pending TCP responses.
 */

#include "dev_md5.h"
#include "fs.h"
#include "fs_bulk.h"
#include "libuser.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip_port.h"
#include "runtime.h"

#define DEV_PORT_BASE 9004
#define DEV_PORT_TRIES 16
#define DEV_MAX_CONNS 4
#define DEV_HDR_MAX 1024
#define DEV_PATH_MAX 48
#define DEV_BODY_MAX 2048
#define DEV_FILE_CHUNK 4096
#define DEV_EXEC_MAX (48UL * 1024UL * 1024UL)

typedef enum {
    CONN_FREE = 0,
    CONN_HEADER,
    CONN_PUT,
    CONN_RUN,
    CONN_TX,
} conn_state_t;

typedef struct {
    struct tcp_pcb *pcb;
    conn_state_t state;
    char hdr[DEV_HDR_MAX + 1];
    unsigned int hdr_len;
    unsigned int hdr_off;
    char path[DEV_PATH_MAX];
    char tmp_path[DEV_PATH_MAX];
    int slot;
    char expected_md5[33];
    int expected_md5_state; /* 0 absent, 1 valid, -1 malformed */
    char body[DEV_BODY_MAX];
    unsigned int body_len;
    unsigned int body_off;
    unsigned int in_len;
    unsigned int in_got;
    int fd;
    unsigned int file_size;
    unsigned int file_sent;
    int send_file;
    dev_md5_t md5;
} dev_conn_t;

static dev_conn_t g_conns[DEV_MAX_CONNS];
static int g_port;
static int g_reboot_ticks;
static unsigned char g_tx_buf[DEV_FILE_CHUNK];

static int text_eq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s++ != *prefix++) {
            return 0;
        }
    }
    return 1;
}

static int ci_starts(const char *s, const char *prefix) {
    while (*prefix) {
        char a = *s++;
        char b = *prefix++;
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a - 'A' + 'a');
        }
        if (b >= 'A' && b <= 'Z') {
            b = (char)(b - 'A' + 'a');
        }
        if (a != b) {
            return 0;
        }
    }
    return 1;
}

static int contains_ci(const char *hay, const char *needle) {
    for (; *hay; hay++) {
        const char *a = hay;
        const char *b = needle;
        while (*a && *b) {
            char ca = *a;
            char cb = *b;
            if (ca >= 'A' && ca <= 'Z') {
                ca = (char)(ca - 'A' + 'a');
            }
            if (cb >= 'A' && cb <= 'Z') {
                cb = (char)(cb - 'A' + 'a');
            }
            if (ca != cb) {
                break;
            }
            a++;
            b++;
        }
        if (*b == 0) {
            return 1;
        }
    }
    return 0;
}

static unsigned int parse_u(const char *s) {
    unsigned long value = 0;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    while (*s >= '0' && *s <= '9') {
        value = value * 10 + (unsigned long)(*s - '0');
        if (value > 0x7fffffffUL) {
            return 0x7fffffffU;
        }
        s++;
    }
    return (unsigned int)value;
}

static void http_begin(dev_conn_t *c, const char *status,
                       unsigned int content_len) {
    int n = oa_snprintf(c->hdr, sizeof(c->hdr),
                        "HTTP/1.1 %s\r\nContent-Length: %u\r\n"
                        "Access-Control-Allow-Origin: *\r\n"
                        "Access-Control-Allow-Methods: GET, PUT, POST, OPTIONS\r\n"
                        "Access-Control-Allow-Headers: Content-Type, X-Content-MD5\r\n"
                        "Access-Control-Max-Age: 600\r\n"
                        "Connection: close\r\n\r\n",
                        status, content_len);
    if (n < 0) {
        n = 0;
    }
    c->hdr_len = (unsigned int)n;
    c->hdr_off = 0;
    c->body_off = 0;
    c->send_file = 0;
    c->file_sent = 0;
    c->state = CONN_TX;
}

static void http_text(dev_conn_t *c, const char *status, const char *text) {
    unsigned int len = (unsigned int)oa_strlen(text);
    if (len > sizeof(c->body)) {
        len = (unsigned int)sizeof(c->body);
    }
    for (unsigned int i = 0; i < len; i++) {
        c->body[i] = text[i];
    }
    c->body_len = len;
    http_begin(c, status, len);
}

static void send_continue(dev_conn_t *c) {
    static const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";
    if (!c->pcb) {
        return;
    }
    if (tcp_write(c->pcb, cont, (u16_t)(sizeof(cont) - 1),
                  TCP_WRITE_FLAG_COPY) == ERR_OK) {
        (void)tcp_output(c->pcb);
    }
}

static void conn_finish_tcp(dev_conn_t *c) {
    struct tcp_pcb *pcb = c->pcb;
    if (c->fd >= 0) {
        fs_close(c->fd);
        c->fd = -1;
    }
    if (pcb) {
        tcp_arg(pcb, 0);
        tcp_recv(pcb, 0);
        tcp_sent(pcb, 0);
        tcp_err(pcb, 0);
        tcp_poll(pcb, 0, 0);
        (void)tcp_output(pcb);
        if (tcp_close(pcb) != ERR_OK) {
            tcp_abort(pcb);
        }
    }
    c->pcb = 0;
    c->state = CONN_FREE;
    c->send_file = 0;
    c->hdr_len = 0;
    c->hdr_off = 0;
    c->hdr[0] = 0;
    c->path[0] = 0;
    c->tmp_path[0] = 0;
    c->expected_md5[0] = 0;
    c->expected_md5_state = 0;
    c->body_len = 0;
    c->body_off = 0;
    c->in_len = 0;
    c->in_got = 0;
    c->file_size = 0;
    c->file_sent = 0;
}

static void pump_conn(dev_conn_t *c) {
    if (!c || !c->pcb || c->state != CONN_TX) {
        return;
    }
    struct tcp_pcb *pcb = c->pcb;
    int done = 0;
    for (;;) {
        if (c->hdr_off >= c->hdr_len && c->body_off >= c->body_len &&
            (!c->send_file || c->file_sent >= c->file_size)) {
            done = 1;
            break;
        }
        u16_t space = tcp_sndbuf(pcb);
        if (space < 64) {
            break;
        }
        if (c->hdr_off < c->hdr_len) {
            unsigned int remain = c->hdr_len - c->hdr_off;
            unsigned int n = remain < space ? remain : space;
            if (n > 512) {
                n = 512;
            }
            err_t err = tcp_write(pcb, c->hdr + c->hdr_off, (u16_t)n,
                                  TCP_WRITE_FLAG_COPY);
            if (err != ERR_OK) {
                break;
            }
            c->hdr_off += n;
            continue;
        }
        if (c->send_file) {
            unsigned int remain = c->file_size - c->file_sent;
            unsigned int n = remain < space ? remain : space;
            if (n > sizeof(g_tx_buf)) {
                n = (unsigned int)sizeof(g_tx_buf);
            }
            long r = fs_bulk_read(c->fd, g_tx_buf, n);
            if (r < 0) {
                done = 1;
                break;
            }
            if (r == 0) {
                c->file_size = c->file_sent;
                continue;
            }
            err_t err = tcp_write(pcb, g_tx_buf, (u16_t)r,
                                  TCP_WRITE_FLAG_COPY);
            if (err != ERR_OK) {
                (void)fs_lseek(c->fd, -(long)r, FS_SEEK_CUR);
                break;
            }
            c->file_sent += (unsigned int)r;
            if ((unsigned int)r < n) {
                c->file_size = c->file_sent;
            }
            continue;
        }
        if (c->body_off < c->body_len) {
            unsigned int remain = c->body_len - c->body_off;
            unsigned int n = remain < space ? remain : space;
            if (n > 512) {
                n = 512;
            }
            err_t err = tcp_write(pcb, c->body + c->body_off, (u16_t)n,
                                  TCP_WRITE_FLAG_COPY);
            if (err != ERR_OK) {
                break;
            }
            c->body_off += n;
            continue;
        }
    }
    (void)tcp_output(pcb);
    if (done) {
        conn_finish_tcp(c);
    }
}

static void start_get(dev_conn_t *c, const char *path) {
    fs_stat_t st;
    if (fs_stat(path, &st) < 0 || st.type != FS_TYPE_FILE) {
        http_text(c, "404 Not Found", "no such file\n");
        return;
    }
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        http_text(c, "404 Not Found", "no such file\n");
        return;
    }
    c->fd = (int)fd;
    c->file_size = (unsigned int)st.size;
    c->file_sent = 0;
    http_begin(c, "200 OK", c->file_size);
    c->send_file = 1;
}

static void start_md5(dev_conn_t *c, const char *path) {
    fs_stat_t st;
    if (fs_stat(path, &st) < 0 || st.type != FS_TYPE_FILE) {
        http_text(c, "404 Not Found", "no such file\n");
        return;
    }
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        http_text(c, "404 Not Found", "no such file\n");
        return;
    }
    dev_md5_t md5;
    dev_md5_init(&md5);
    unsigned int total = 0;
    long n;
    while ((n = fs_bulk_read(fd, g_tx_buf, sizeof(g_tx_buf))) > 0) {
        dev_md5_update(&md5, g_tx_buf, (unsigned long)n);
        total += (unsigned int)n;
    }
    fs_close(fd);
    if (n < 0) {
        http_text(c, "500 Read Failed", "read failed\n");
        return;
    }
    unsigned char digest[16];
    char hex[33];
    dev_md5_final(&md5, digest);
    dev_md5_hex(digest, hex);
    int len = oa_snprintf(c->body, sizeof(c->body), "md5=%s\nsize=%u\n", hex,
                          total);
    if (len < 0) {
        len = 0;
    }
    if ((unsigned int)len > sizeof(c->body)) {
        len = (int)sizeof(c->body);
    }
    c->body_len = (unsigned int)len;
    http_begin(c, "200 OK", c->body_len);
}

static int put_md5_header(const char *value, char out[33]) {
    while (*value == ' ' || *value == '\t') {
        value++;
    }
    const char *end = value;
    while (*end) {
        end++;
    }
    while (end > value && (end[-1] == ' ' || end[-1] == '\t')) {
        end--;
    }
    if ((unsigned long)(end - value) != 32) {
        return -1;
    }
    for (int i = 0; i < 32; i++) {
        char ch = value[i];
        if (ch >= 'A' && ch <= 'F') {
            ch = (char)(ch - 'A' + 'a');
        }
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return -1;
        }
        out[i] = ch;
    }
    out[32] = 0;
    return 0;
}

static int make_put_temp_path(const dev_conn_t *c, char *out,
                              unsigned long cap) {
    const char *path = c->path;
    unsigned long len = (unsigned long)oa_strlen(path);
    if (len == 0 || path[len - 1] == '/') {
        return -1;
    }
    unsigned long slash = len;
    while (slash > 0 && path[slash - 1] != '/') {
        slash--;
    }
    if (slash == 0 || slash + 8 > cap) {
        return -1;
    }
    unsigned long pos = 0;
    for (unsigned long i = 0; i < slash; i++) {
        out[pos++] = path[i];
    }
    out[pos++] = 'U';
    out[pos++] = 'P';
    out[pos++] = (char)('0' + (c->slot % 10));
    out[pos++] = '.';
    out[pos++] = 'T';
    out[pos++] = 'M';
    out[pos++] = 'P';
    out[pos] = 0;
    return 0;
}

static int verify_put_temp(const dev_conn_t *c, const unsigned char digest[16]) {
    fs_stat_t st;
    if (fs_stat(c->tmp_path, &st) < 0 || st.type != FS_TYPE_FILE ||
        st.size != c->in_got) {
        return -1;
    }
    long fd = fs_open(c->tmp_path, FS_O_RDONLY);
    if (fd < 0) {
        return -1;
    }
    dev_md5_t md5;
    dev_md5_init(&md5);
    unsigned int total = 0;
    long n;
    while ((n = fs_bulk_read((int)fd, g_tx_buf, sizeof(g_tx_buf))) > 0) {
        dev_md5_update(&md5, g_tx_buf, (unsigned long)n);
        total += (unsigned int)n;
    }
    (void)fs_close((int)fd);
    if (n < 0 || total != c->in_got) {
        return -1;
    }
    unsigned char actual[16];
    dev_md5_final(&md5, actual);
    for (int i = 0; i < 16; i++) {
        if (actual[i] != digest[i]) {
            return -1;
        }
    }
    return 0;
}

static void finish_put(dev_conn_t *c) {
    if (c->fd >= 0) {
        long sync_rc = fs_fsync(c->fd);
        long close_rc = fs_close(c->fd);
        c->fd = -1;
        if (sync_rc < 0 || close_rc < 0) {
            long urc = fs_unlink(c->tmp_path);
            char msg[96];
            oa_snprintf(msg, sizeof(msg),
                        "flush failed sync=%ld close=%ld unlink=%ld\n",
                        sync_rc, close_rc, urc);
            http_text(c, "500 Write Failed", msg);
            return;
        }
    }
    unsigned char digest[16];
    char hex[33];
    dev_md5_final(&c->md5, digest);
    dev_md5_hex(digest, hex);
    if (verify_put_temp(c, digest) != 0) {
        (void)fs_unlink(c->tmp_path);
        http_text(c, "500 Verify Failed", "md5 verify failed\n");
        return;
    }
    if (c->expected_md5_state > 0 && !text_eq(hex, c->expected_md5)) {
        (void)fs_unlink(c->tmp_path);
        http_text(c, "422 MD5 Mismatch", "md5 mismatch\n");
        return;
    }
    long rrc = fs_rename(c->tmp_path, c->path);
    if (rrc < 0) {
        (void)fs_unlink(c->tmp_path);
        http_text(c, "500 Rename Failed", "rename failed\n");
        return;
    }
    c->tmp_path[0] = 0;
    int len = oa_snprintf(c->body, sizeof(c->body), "OK\nmd5=%s\nsize=%u\n",
                          hex, c->in_got);
    if (len < 0) {
        len = 0;
    }
    if ((unsigned int)len > sizeof(c->body)) {
        len = (int)sizeof(c->body);
    }
    c->body_len = (unsigned int)len;
    http_begin(c, "200 OK", c->body_len);
}

static void begin_reboot(dev_conn_t *c) {
    http_text(c, "200 OK", "rebooting\n");
    g_reboot_ticks = 20;
}

static long dev_exec_path(const char *path, const fs_stat_t *st,
                          const char *name, char *const argv[], int argc) {
    if (!st || st->type != FS_TYPE_FILE || st->size == 0) {
        return -22;
    }
    if (st->size > DEV_EXEC_MAX) {
        return -12;
    }
    long fd = fs_open(path, FS_O_RDONLY);
    if (fd < 0) {
        return fd;
    }
    long size = (long)st->size;
    long buf = rt_mmap(0, size, OA_PROT_READ | OA_PROT_WRITE, 0, -1, 0);
    if (buf <= 0) {
        (void)fs_close((int)fd);
        return buf < 0 ? buf : -12;
    }
    long total = fs_bulk_read((int)fd, (void *)buf, (unsigned long)size);
    (void)fs_close((int)fd);
    long pid = total == size
                   ? rt_exec_image_args((const void *)buf,
                                        (unsigned long)total, name, argv)
                   : (total < 0 ? total : -5);
    (void)rt_munmap(buf, size);
    return pid;
}

static void run_spawn(dev_conn_t *c, char *arg) {
    while (*arg == ' ' || *arg == '\t') {
        arg++;
    }
    char *argv[17];
    int argc = oa_split_line(arg, argv, 17);
    if (argc == 0 || !argv[0] || !argv[0][0]) {
        http_text(c, "400 Bad Request", "spawn needs app name\n");
        return;
    }
    if (argc > 16) {
        http_text(c, "400 Bad Request", "too many arguments\n");
        return;
    }
    const char *name = argv[0];
    const char *base = name;
    for (unsigned int i = 0; name[i]; i++) {
        if (name[i] == '/') {
            base = name + i + 1;
        }
    }
    if (!*base) {
        http_text(c, "400 Bad Request", "bad app name\n");
        return;
    }
    if (oa_strlen(base) >= 48) {
        http_text(c, "400 Bad Request", "name too long\n");
        return;
    }
    char path[FS_PATH_MAX + 1];
    int plen = name[0] == '/'
                   ? oa_snprintf(path, sizeof(path), "%s", name)
                   : oa_snprintf(path, sizeof(path), "/bin/%s", name);
    if (plen < 0 || (unsigned int)plen >= sizeof(path)) {
        http_text(c, "400 Bad Request", "path too long\n");
        return;
    }
    fs_stat_t st;
    long pid = -1;
    if (fs_stat(path, &st) == 0) {
        pid = dev_exec_path(path, &st, base, argv, argc);
    } else if (name[0] != '/') {
        long rc = rt_spawn(name);
        if (rc > 0) {
            pid = rc;
        } else if (rc != -22) {
            pid = rc;
        }
    }
    char out[96];
    if (pid > 0) {
        oa_snprintf(out, sizeof(out), "pid=%ld\n", pid);
        http_text(c, "200 OK", out);
    } else if (pid == -1) {
        oa_snprintf(out, sizeof(out), "not found: %s\n", path);
        http_text(c, "404 Not Found", out);
    } else {
        oa_snprintf(out, sizeof(out), "spawn failed: %ld\n", pid);
        http_text(c, "500 Spawn Failed", out);
    }
}

static void run_ls(dev_conn_t *c, const char *arg) {
    char path[DEV_PATH_MAX];
    while (*arg == ' ' || *arg == '\t') {
        arg++;
    }
    if (*arg) {
        int n = oa_snprintf(path, sizeof(path), "%s", arg);
        if (n < 0 || (unsigned int)n >= sizeof(path)) {
            http_text(c, "400 Bad Request", "path too long\n");
            return;
        }
    } else {
        path[0] = '/';
        path[1] = 0;
    }
    char out[DEV_BODY_MAX];
    unsigned int len = 0;
    out[0] = 0;
    fs_dirent_t entry;
    unsigned long cursor = 0;
    int count = 0;
    long rc = 0;
    while ((rc = fs_readdir(path, cursor++, &entry)) > 0) {
        int n = oa_snprintf(out + len, sizeof(out) - len, "%s%s\n",
                            entry.name,
                            entry.type == FS_TYPE_DIR ? "/" : "");
        if (n < 0 || (unsigned int)n >= sizeof(out) - len) {
            break;
        }
        len += (unsigned int)n;
        count++;
    }
    if (count == 0 && rc < 0) {
        char msg[64];
        oa_snprintf(msg, sizeof(msg), "ls failed: %ld\n", rc);
        http_text(c, "500 Ls Failed", msg);
        return;
    }
    if (len == 0) {
        http_text(c, "200 OK", "(empty)\n");
        return;
    }
    http_text(c, "200 OK", out);
}

static void execute_run(dev_conn_t *c) {
    c->body[c->in_len] = 0;
    char *cmd = c->body;
    while (*cmd == ' ' || *cmd == '\t' || *cmd == '\r' || *cmd == '\n') {
        cmd++;
    }
    long len = (long)oa_strlen(cmd);
    while (len > 0) {
        char tail = cmd[len - 1];
        if (tail != '\r' && tail != '\n' && tail != ' ' && tail != '\t') {
            break;
        }
        cmd[--len] = 0;
    }
    if (len == 0) {
        http_text(c, "400 Bad Request", "empty command\n");
        return;
    }
    if (text_eq(cmd, "ps")) {
        long n = rt_task_info(c->body, sizeof(c->body));
        if (n < 0) {
            http_text(c, "500 Run Failed", "ps failed\n");
            return;
        }
        if (n > (long)sizeof(c->body)) {
            n = (long)sizeof(c->body);
        }
        c->body_len = (unsigned int)n;
        http_begin(c, "200 OK", c->body_len);
        return;
    }
    if (text_eq(cmd, "ls") || starts_with(cmd, "ls ")) {
        run_ls(c, cmd + 2);
        return;
    }
    if (starts_with(cmd, "cat ")) {
        const char *path = cmd + 4;
        while (*path == ' ' || *path == '\t') {
            path++;
        }
        if (!*path) {
            http_text(c, "400 Bad Request", "cat needs path\n");
            return;
        }
        if (oa_strlen(path) >= DEV_PATH_MAX) {
            http_text(c, "400 Bad Request", "path too long\n");
            return;
        }
        start_get(c, path);
        return;
    }
    if (starts_with(cmd, "spawn ")) {
        run_spawn(c, cmd + 6);
        return;
    }
    if (starts_with(cmd, "kill ")) {
        const char *arg = cmd + 5;
        while (*arg == ' ' || *arg == '\t') {
            arg++;
        }
        unsigned int pid = parse_u(arg);
        if (pid == 0) {
            http_text(c, "400 Bad Request", "kill needs pid\n");
            return;
        }
        long rc = rt_kill((int)pid);
        char out[64];
        if (rc >= 0) {
            oa_snprintf(out, sizeof(out), "killed %u\n", pid);
            http_text(c, "200 OK", out);
        } else {
            oa_snprintf(out, sizeof(out), "kill failed: %ld\n", rc);
            http_text(c, "500 Kill Failed", out);
        }
        return;
    }
    if (text_eq(cmd, "reboot")) {
        begin_reboot(c);
        return;
    }
    if (text_eq(cmd, "screenshot")) {
        long fd = fs_open("/fat/.screenshot",
                          FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
        if (fd < 0) {
            http_text(c, "500 Screenshot Failed", "open failed\n");
            return;
        }
        (void)fs_write(fd, "1\n", 2);
        (void)fs_close(fd);
        http_text(c, "200 OK", "requested\n");
        return;
    }
    if (text_eq(cmd, "help")) {
        http_text(c, "200 OK",
                  "commands: ps, ls [path], cat <path>, spawn <app> [args], "
                  "kill <pid>, screenshot, reboot, <app|/path> [args]\n");
        return;
    }
    /* Generic mode: any other command is resolved as /bin/<cmd> (or an
     * explicit path) and executed through rt_exec_image_args with argv. */
    run_spawn(c, cmd);
}

static void handle_get(dev_conn_t *c) {
    if (text_eq(c->path, "/")) {
        http_text(c, "200 OK", "[dev] OS-Anything dev server\n");
        return;
    }
    if (text_eq(c->path, "/fatstat")) {
        unsigned int info[8] = {0};
        if (fs_bulk_fat_info(info) != 0) {
            http_text(c, "500 FatStat Failed", "fatstat failed\n");
            return;
        }
        int n = oa_snprintf(c->body, sizeof(c->body),
                            "cs=%u clusters=%u free=%u max_run=%u runs8=%u "
                            "hint=%u fat=%u copies=%u\n",
                            info[0], info[1], info[5], info[6], info[7],
                            info[2], info[3], info[4]);
        if (n < 0) {
            n = 0;
        }
        if ((unsigned int)n > sizeof(c->body)) {
            n = (int)sizeof(c->body);
        }
        c->body_len = (unsigned int)n;
        http_begin(c, "200 OK", c->body_len);
        return;
    }
    if (starts_with(c->path, "/md5/")) {
        const char *rest = c->path + 5;
        char file[DEV_PATH_MAX];
        int n;
        if (rest[0] == '/') {
            n = oa_snprintf(file, sizeof(file), "%s", rest);
        } else {
            n = oa_snprintf(file, sizeof(file), "/%s", rest);
        }
        if (n < 0 || (unsigned int)n >= sizeof(file)) {
            http_text(c, "400 Bad Request", "path too long\n");
            return;
        }
        start_md5(c, file);
        return;
    }
    if (text_eq(c->path, "/netstat")) {
        unsigned int st[27] = {0};
        int n = tcpip_net_stats(st, 27);
        if (n < 0) {
            http_text(c, "500 NetStat Failed", "net stats failed\n");
            return;
        }
        int m = oa_snprintf(c->body, sizeof(c->body),
                            "net_rx=%u net_drop=%u net_tx=%u\n"
                            "dp_tx=%u dp_tx_done=%u dp_tx_err=%u "
                            "dp_rx=%u dp_rx_deliver=%u dp_rx_drop=%u "
                            "dp_refill=%u dp_complete=%u dp_active=%u "
                            "dp_failed=%u dp_tx_rate=0x%x dp_rx_rate=0x%x\n"
                            "sta_tx=%u sta_done=%u sta_err=%u sta_rx=%u "
                            "sta_data_tx=%u sta_data_rx=%u ba_ok=%u "
                            "ba_req=%u ba_window=%u width=%u nss=%u "
                            "link=%u\n",
                            st[0], st[1], st[2], st[3], st[4], st[5],
                            st[6], st[7], st[8], st[9], st[10], st[11],
                            st[12], st[13], st[14], st[15], st[16], st[17],
                            st[18], st[19], st[20], st[21], st[22], st[23],
                            st[24], st[25], st[26]);
        if (m < 0) {
            m = 0;
        }
        if ((unsigned int)m > sizeof(c->body)) {
            m = (int)sizeof(c->body);
        }
        c->body_len = (unsigned int)m;
        http_begin(c, "200 OK", c->body_len);
        return;
    }
    start_get(c, c->path);
}

static int header_complete(const dev_conn_t *c) {
    if (c->hdr_len >= 4) {
        const char *p = c->hdr + c->hdr_len - 4;
        if (p[0] == '\r' && p[1] == '\n' && p[2] == '\r' && p[3] == '\n') {
            return 1;
        }
    }
    if (c->hdr_len >= 2) {
        const char *p = c->hdr + c->hdr_len - 2;
        if (p[0] == '\n' && p[1] == '\n') {
            return 1;
        }
    }
    return 0;
}

static void finish_header(dev_conn_t *c) {
    char method[8];
    char *line = c->hdr;
    char *end = line;
    while (*end && *end != '\r' && *end != '\n') {
        end++;
    }
    char *p = line;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    char *mstart = p;
    while (*p && *p != ' ' && *p != '\t') {
        p++;
    }
    unsigned int mlen = (unsigned int)(p - mstart);
    if (mlen == 0 || mlen >= sizeof(method)) {
        http_text(c, "400 Bad Request", "bad request line\n");
        return;
    }
    for (unsigned int i = 0; i < mlen; i++) {
        method[i] = mstart[i];
    }
    method[mlen] = 0;
    while (*p == ' ' || *p == '\t') {
        p++;
    }
    char *tstart = p;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        p++;
    }
    unsigned int tlen = (unsigned int)(p - tstart);
    if (tlen == 0) {
        http_text(c, "400 Bad Request", "missing target\n");
        return;
    }
    unsigned int plen = 0;
    for (unsigned int i = 0; i < tlen && tstart[i] != '?'; i++) {
        if (plen + 1 < sizeof(c->path)) {
            c->path[plen++] = tstart[i];
        }
    }
    c->path[plen] = 0;
    if (c->path[0] != '/') {
        http_text(c, "400 Bad Request", "bad target\n");
        return;
    }

    unsigned int content_length = 0;
    int has_length = 0;
    int expect_continue = 0;
    c->expected_md5[0] = 0;
    c->expected_md5_state = 0;
    char *h = end;
    if (h[0] == '\r' && h[1] == '\n') {
        h += 2;
    } else if (h[0] == '\n') {
        h += 1;
    }
    while (*h) {
        char *e = h;
        while (*e && *e != '\r' && *e != '\n') {
            e++;
        }
        if (e == h) {
            break;
        }
        char saved = *e;
        *e = 0;
        if (ci_starts(h, "content-length:")) {
            content_length = parse_u(h + 15);
            has_length = 1;
        } else if (ci_starts(h, "expect:") &&
                   contains_ci(h + 7, "100-continue")) {
            expect_continue = 1;
        } else if (ci_starts(h, "x-content-md5:")) {
            c->expected_md5_state =
                put_md5_header(h + 14, c->expected_md5) == 0 ? 1 : -1;
        }
        *e = saved;
        if (*e == '\r' && e[1] == '\n') {
            h = e + 2;
        } else if (*e == '\n') {
            h = e + 1;
        } else {
            break;
        }
    }

    if (text_eq(method, "OPTIONS")) {
        http_text(c, "200 OK", "");
        return;
    }
    if (text_eq(method, "GET")) {
        handle_get(c);
        return;
    }
    if (text_eq(method, "PUT")) {
        if (!has_length || content_length == 0) {
            http_text(c, "400 Bad Request", "missing body\n");
            return;
        }
        if (c->expected_md5_state < 0) {
            http_text(c, "400 Bad Request", "bad md5 header\n");
            return;
        }
        if (make_put_temp_path(c, c->tmp_path, sizeof(c->tmp_path)) != 0) {
            http_text(c, "400 Bad Request", "path too long\n");
            return;
        }
        (void)fs_unlink(c->tmp_path);
        long fd = fs_open(c->tmp_path,
                          FS_O_WRONLY | FS_O_CREAT | FS_O_TRUNC);
        if (fd < 0) {
            http_text(c, "500 Open Failed", "open failed\n");
            return;
        }
        c->fd = (int)fd;
        c->in_len = content_length;
        c->in_got = 0;
        dev_md5_init(&c->md5);
        c->state = CONN_PUT;
        if (expect_continue) {
            send_continue(c);
        }
        return;
    }
    if (text_eq(method, "POST")) {
        if (text_eq(c->path, "/reboot")) {
            begin_reboot(c);
            return;
        }
        if (text_eq(c->path, "/run")) {
            if (!has_length || content_length == 0 ||
                content_length >= sizeof(c->body)) {
                http_text(c, "400 Bad Request", "bad command length\n");
                return;
            }
            c->in_len = content_length;
            c->in_got = 0;
            c->state = CONN_RUN;
            if (expect_continue) {
                send_continue(c);
            }
            return;
        }
        http_text(c, "404 Not Found", "not found\n");
        return;
    }
    http_text(c, "405 Method Not Allowed", "method not allowed\n");
}

static void conn_feed(dev_conn_t *c, const unsigned char *data,
                      unsigned int len) {
    unsigned int i = 0;
    while (i < len) {
        if (c->state == CONN_HEADER) {
            if (c->hdr_len >= DEV_HDR_MAX) {
                http_text(c, "400 Bad Request", "header too large\n");
                return;
            }
            char ch = (char)data[i++];
            c->hdr[c->hdr_len++] = ch;
            c->hdr[c->hdr_len] = 0;
            if (header_complete(c)) {
                finish_header(c);
                if (c->state == CONN_TX) {
                    return;
                }
            }
        } else if (c->state == CONN_PUT) {
            unsigned int remain = c->in_len - c->in_got;
            unsigned int n = len - i;
            if (n > remain) {
                n = remain;
            }
            if (n > 0) {
                long w = fs_bulk_write(c->fd, data + i, n);
                if (w != (long)n) {
                    int keep = c->fd;
                    long crc = fs_close(c->fd);
                    c->fd = -1;
                    long urc = fs_unlink(c->tmp_path);
                    c->tmp_path[0] = 0;
                    char msg[96];
                    oa_snprintf(msg, sizeof(msg),
                                "write failed w=%ld n=%u got=%u close=%ld "
                                "unlink=%ld fd=%d\n",
                                w, n, c->in_got, crc, urc, keep);
                    http_text(c, "500 Write Failed", msg);
                    return;
                }
                dev_md5_update(&c->md5, data + i, n);
                c->in_got += n;
                i += n;
            }
            if (c->in_got >= c->in_len) {
                finish_put(c);
                return;
            }
        } else if (c->state == CONN_RUN) {
            unsigned int remain = c->in_len - c->in_got;
            unsigned int n = len - i;
            if (n > remain) {
                n = remain;
            }
            if (n > 0) {
                memcpy(c->body + c->in_got, data + i, n);
                c->in_got += n;
                i += n;
            }
            if (c->in_got >= c->in_len) {
                execute_run(c);
                return;
            }
        } else {
            break;
        }
    }
}

static err_t dev_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p,
                      err_t err) {
    (void)err;
    dev_conn_t *c = (dev_conn_t *)arg;
    if (!c || c->pcb != pcb) {
        if (p) {
            pbuf_free(p);
        }
        return ERR_OK;
    }
    if (!p) {
        if (c->fd >= 0) {
            fs_close(c->fd);
            c->fd = -1;
        }
        if (c->state == CONN_PUT && c->in_got < c->in_len) {
            if (c->tmp_path[0]) {
                fs_unlink(c->tmp_path);
            }
            c->tmp_path[0] = 0;
        }
        conn_finish_tcp(c);
        return ERR_OK;
    }
    for (struct pbuf *q = p; q != 0; q = q->next) {
        if (q->len > 0) {
            conn_feed(c, (const unsigned char *)q->payload,
                      (unsigned int)q->len);
        }
        if (c->state == CONN_FREE) {
            break;
        }
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    if (c->state == CONN_TX) {
        pump_conn(c);
    }
    return ERR_OK;
}

static void dev_err(void *arg, err_t err) {
    (void)err;
    dev_conn_t *c = (dev_conn_t *)arg;
    if (!c) {
        return;
    }
    if (c->fd >= 0) {
        fs_close(c->fd);
        c->fd = -1;
    }
    if (c->state == CONN_PUT && c->in_got < c->in_len && c->tmp_path[0]) {
        fs_unlink(c->tmp_path);
    }
    memset(c, 0, sizeof(*c));
    c->fd = -1;
    c->state = CONN_FREE;
}

static err_t dev_accept(void *arg, struct tcp_pcb *newpcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !newpcb) {
        return ERR_VAL;
    }
    dev_conn_t *c = 0;
    for (int i = 0; i < DEV_MAX_CONNS; i++) {
        if (g_conns[i].state == CONN_FREE && !g_conns[i].pcb) {
            c = &g_conns[i];
            memset(c, 0, sizeof(*c));
            break;
        }
    }
    if (!c) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    c->pcb = newpcb;
    c->state = CONN_HEADER;
    c->slot = (int)(c - g_conns);
    c->fd = -1;
    tcp_arg(newpcb, c);
    tcp_recv(newpcb, dev_recv);
    tcp_err(newpcb, dev_err);
    return ERR_OK;
}

static int http_listen(void) {
    for (int port = DEV_PORT_BASE; port < DEV_PORT_BASE + DEV_PORT_TRIES;
         port++) {
        struct tcp_pcb *pcb = tcp_new();
        if (!pcb) {
            return -1;
        }
        if (tcp_bind(pcb, IP_ADDR_ANY, (u16_t)port) != ERR_OK) {
            (void)tcp_close(pcb);
            continue;
        }
        struct tcp_pcb *listen_pcb = tcp_listen(pcb);
        if (!listen_pcb) {
            (void)tcp_close(pcb);
            return -1;
        }
        tcp_accept(listen_pcb, dev_accept);
        g_port = port;
        return 0;
    }
    return -1;
}

int main(void) {
    rt_console_puts("[dev] starting\n");
    if (tcpip_init("net0") != 0) {
        rt_console_puts("[dev] lwip init failed\n");
        rt_exit(1);
        return 1;
    }
    if (http_listen() != 0) {
        rt_console_puts("[dev] listen failed\n");
        rt_exit(1);
        return 1;
    }
    char line[144];
    oa_snprintf(line, sizeof(line),
                "[dev] lwip dhcp port %d ready\n", g_port);
    rt_console_puts(line);
    char last_ip[16];
    memset(last_ip, 0, sizeof(last_ip));
    int last_link = -1;
    unsigned int last_status_ms = 0;
    for (;;) {
        if (tcpip_poll() != 0) {
            rt_console_puts("[dev] poll failed\n");
            rt_clock_rpc(OA_IPC_OP_CLOCK_SLEEP, 100);
            continue;
        }
        unsigned int now = tcpip_now_ms();
        if (last_status_ms == 0 || now - last_status_ms >= 5000) {
            last_status_ms = now ? now : 1;
            oa_snprintf(line, sizeof(line), "[dev] status link=%d ip=%d\n",
                        tcpip_link_up(), tcpip_have_ip());
            rt_console_puts(line);
        }
        int link = tcpip_link_up();
        if (link != last_link) {
            last_link = link;
            rt_console_puts(link ? "[dev] link up\n" : "[dev] link down\n");
        }
        if (tcpip_have_ip()) {
            char ip[16];
            tcpip_ip_string(ip, sizeof(ip));
            if (!text_eq(ip, last_ip)) {
                for (unsigned int i = 0; i < sizeof(last_ip); i++) {
                    last_ip[i] = ip[i];
                    if (!ip[i]) {
                        break;
                    }
                }
                oa_snprintf(line, sizeof(line),
                            "[dev] dhcp ip %s/24 port %d ready\n",
                            ip, g_port);
                rt_console_puts(line);
            }
        }
        for (int i = 0; i < DEV_MAX_CONNS; i++) {
            dev_conn_t *c = &g_conns[i];
            if (c->pcb && c->state == CONN_TX) {
                pump_conn(c);
            }
        }
        if (g_reboot_ticks > 0) {
            g_reboot_ticks--;
            if (g_reboot_ticks == 0) {
                rt_console_puts("[dev] rebooting\n");
                rt_reboot();
            }
        }
        rt_clock_rpc(OA_IPC_OP_CLOCK_SLEEP, 1);
    }
    return 0;
}