/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-19
 *
 * ESP32-C3 watch serial shell (USB Serial/JTAG).  Runs as its own process,
 * parses commands line-by-line and controls UI pages / auto-play and WLAN.
 */

#include "watch_shell.h"

#include "cpu.h"
#include "process.h"
#include "serial.h"
#include "string.h"
#include "timer.h"
#include "watch_ui.h"
#include "wlan.h"

#define SHELL_LINE_MAX 128
#define SHELL_MAX_ARGS 6

static char s_line[SHELL_LINE_MAX];
static unsigned int s_line_len;
static int s_ignore_lf;

static int str_eq_ci(const char *a, const char *b) {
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

static void shell_prompt(void) {
    serial_puts("osa> ");
}

static void shell_error(const char *message) {
    serial_puts("err: ");
    serial_puts(message);
    serial_putc('\n');
}

static void put_2digits(unsigned int value) {
    if (value < 10U) {
        serial_putc('0');
    }
    serial_putu((unsigned long long)value);
}

static void print_onoff(int value) {
    serial_puts(value ? "on" : "off");
}

static void cmd_help(void) {
    serial_puts("commands:\n"
                "  help\n"
                "  page <clock|stopwatch|calendar|calc|wifi|system|next|prev>\n"
                "  auto <on|off|status>\n"
                "  wifi <on|off|scan|list|status|auto on|off|connect <ssid> [password]|disconnect>\n"
                "  ps\n"
                "  sys\n");
}

static void cmd_page(int argc, char **argv) {
    if (argc < 2) {
        int cur = watch_ui_current_page();
        serial_puts("page: ");
        serial_puts(watch_ui_page_name(cur));
        serial_puts(" (");
        serial_putu((unsigned long long)(cur + 1));
        serial_putc('/');
        serial_putu((unsigned long long)watch_ui_page_count());
        serial_puts(")\n");
        return;
    }
    if (argc > 2) {
        shell_error("usage: page <name|next|prev>");
        return;
    }
    if (watch_ui_open_page_name(argv[1]) != 0) {
        shell_error("unknown page (type help)");
        return;
    }
    serial_puts("page request: ");
    serial_puts(argv[1]);
    serial_putc('\n');
}

static void cmd_auto(int argc, char **argv) {
    if (argc < 2 || str_eq_ci(argv[1], "status")) {
        serial_puts("auto: ");
        print_onoff(watch_ui_auto_enabled());
        serial_putc('\n');
        return;
    }
    if (argc > 2) {
        shell_error("usage: auto <on|off|status>");
        return;
    }
    if (str_eq_ci(argv[1], "on") || str_eq_ci(argv[1], "1")) {
        watch_ui_set_auto(1);
    } else if (str_eq_ci(argv[1], "off") || str_eq_ci(argv[1], "0")) {
        watch_ui_set_auto(0);
    } else {
        shell_error("usage: auto <on|off|status>");
        return;
    }
    serial_puts("auto: ");
    print_onoff(watch_ui_auto_enabled());
    serial_putc('\n');
}

static void print_wifi_status(void) {
    wlan_status_t status;
    wlan_get_status(&status);
    serial_puts("wifi: ");
    print_onoff(status.enabled);
    serial_puts(" auto=");
    print_onoff(status.auto_scan);
    serial_puts(" scanning=");
    print_onoff(status.scanning);
    serial_puts(" aps=");
    serial_putu((unsigned long long)status.scan_count);
    serial_puts(" selected=");
    if (status.selected_ap >= 0 && status.selected_ssid[0] != '\0') {
        serial_puts(status.selected_ssid);
    } else {
        serial_puts("none");
    }
    serial_putc('\n');
}

static void print_wifi_list(void) {
    wlan_status_t status;
    wlan_get_status(&status);
    if (status.scan_count <= 0) {
        serial_puts("no networks\n");
        return;
    }
    int count = status.scan_count;
    if (count > WLAN_MAX_APS) {
        count = WLAN_MAX_APS;
    }
    for (int i = 0; i < count; i++) {
        serial_puts(i == status.selected_ap ? "  * " : "    ");
        serial_putu((unsigned long long)i);
        serial_puts(": ");
        serial_puts(status.aps[i].ssid);
        serial_puts("  (");
        int rssi = (int)status.aps[i].rssi;
        if (rssi < 0) {
            serial_putc('-');
            rssi = -rssi;
        }
        serial_putu((unsigned long long)rssi);
        serial_puts(" dBm)\n");
    }
}

static void cmd_wifi(int argc, char **argv) {
    if (argc < 2 || str_eq_ci(argv[1], "status")) {
        print_wifi_status();
        return;
    }
    if (str_eq_ci(argv[1], "on")) {
        if (wlan_set_enabled(1) != 0) {
            shell_error("wifi on failed");
            return;
        }
        serial_puts("wifi: on\n");
        return;
    }
    if (str_eq_ci(argv[1], "off")) {
        if (wlan_set_enabled(0) != 0) {
            shell_error("wifi off failed");
            return;
        }
        serial_puts("wifi: off\n");
        return;
    }
    if (str_eq_ci(argv[1], "scan")) {
        if (wlan_scan_request() != 0) {
            shell_error("scan failed (wifi off?)");
            return;
        }
        serial_puts("scan requested\n");
        return;
    }
    if (str_eq_ci(argv[1], "list")) {
        print_wifi_list();
        return;
    }
    if (str_eq_ci(argv[1], "auto")) {
        if (argc < 3) {
            shell_error("usage: wifi auto <on|off>");
            return;
        }
        if (str_eq_ci(argv[2], "on")) {
            wlan_set_auto_scan(1);
        } else if (str_eq_ci(argv[2], "off")) {
            wlan_set_auto_scan(0);
        } else {
            shell_error("usage: wifi auto <on|off>");
            return;
        }
        serial_puts("wifi auto: ");
        print_onoff(str_eq_ci(argv[2], "on"));
        serial_putc('\n');
        return;
    }
    if (str_eq_ci(argv[1], "connect")) {
        if (argc < 3) {
            shell_error("usage: wifi connect <ssid> [password]");
            return;
        }
        const char *password = argc >= 4 ? argv[3] : "";
        if (wlan_connect(argv[2], password) != 0) {
            shell_error("connect failed (ssid invalid?)");
            return;
        }
        serial_puts("connect requested: ");
        serial_puts(argv[2]);
        serial_putc('\n');
        return;
    }
    if (str_eq_ci(argv[1], "disconnect")) {
        if (wlan_disconnect() != 0) {
            shell_error("disconnect failed");
            return;
        }
        serial_puts("wifi: disconnected\n");
        return;
    }
    shell_error("unknown wifi command (type help)");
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
            serial_putu((unsigned long long)info.cpu);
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

static void cmd_sys(void) {
    unsigned int hz = timer_freq();
    unsigned long long secs = hz ? timer_ticks() / hz : 0;
    unsigned int hours = (unsigned int)((secs / 3600ULL) % 100ULL);
    unsigned int minutes = (unsigned int)((secs / 60ULL) % 60ULL);
    unsigned int seconds = (unsigned int)(secs % 60ULL);
    int page = watch_ui_current_page();
    wlan_status_t status;
    wlan_get_status(&status);

    serial_puts("uptime ");
    put_2digits(hours);
    serial_putc(':');
    put_2digits(minutes);
    serial_putc(':');
    put_2digits(seconds);
    serial_puts(" page=");
    serial_puts(watch_ui_page_name(page));
    serial_puts(" (");
    serial_putu((unsigned long long)(page + 1));
    serial_putc('/');
    serial_putu((unsigned long long)watch_ui_page_count());
    serial_puts(") auto=");
    print_onoff(watch_ui_auto_enabled());
    serial_puts(" wifi=");
    print_onoff(status.enabled);
    serial_puts(" aps=");
    serial_putu((unsigned long long)status.scan_count);
    serial_puts(" selected=");
    if (status.selected_ap >= 0 && status.selected_ssid[0] != '\0') {
        serial_puts(status.selected_ssid);
    } else {
        serial_puts("none");
    }
    serial_putc('\n');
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

static void shell_execute(void) {
    serial_putc('\n');
    s_line[s_line_len] = '\0';
    char *argv[SHELL_MAX_ARGS];
    int argc = tokenize(s_line, argv, SHELL_MAX_ARGS);
    if (argc > 0) {
        if (str_eq_ci(argv[0], "help") || str_eq_ci(argv[0], "?")) {
            cmd_help();
        } else if (str_eq_ci(argv[0], "page") ||
                   str_eq_ci(argv[0], "open")) {
            cmd_page(argc, argv);
        } else if (str_eq_ci(argv[0], "auto")) {
            cmd_auto(argc, argv);
        } else if (str_eq_ci(argv[0], "wifi") ||
                   str_eq_ci(argv[0], "wlan")) {
            cmd_wifi(argc, argv);
        } else if (str_eq_ci(argv[0], "ps")) {
            cmd_ps();
        } else if (str_eq_ci(argv[0], "sys") ||
                   str_eq_ci(argv[0], "status")) {
            cmd_sys();
        } else {
            shell_error("unknown command (type help)");
        }
    }
    s_line_len = 0;
    shell_prompt();
}

static void shell_feed(int c) {
    if (c == '\r') {
        s_ignore_lf = 1;
        shell_execute();
        return;
    }
    if (c == '\n') {
        if (s_ignore_lf) {
            s_ignore_lf = 0;
            return;
        }
        shell_execute();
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
    if (s_line_len + 1U < SHELL_LINE_MAX) {
        s_line[s_line_len++] = (char)c;
        serial_putc((char)c);
    }
}

void watch_shell_entry(void *arg) {
    (void)arg;
    serial_puts("[watch] proc shell online\n");
    s_line_len = 0;
    s_ignore_lf = 0;
    /* Let the other boot processes finish their log lines before drawing the
     * first prompt, otherwise it gets buried in the middle of boot output. */
    unsigned int hz = timer_freq();
    if (hz == 0) {
        hz = 100U;
    }
    unsigned long long start = timer_ticks();
    unsigned long long wait = ((unsigned long long)hz * 150ULL) / 1000ULL;
    if (wait == 0) {
        wait = 1;
    }
    while (timer_ticks() - start < wait) {
        cpu_wfi();
    }
    shell_prompt();
    for (;;) {
        int got = 0;
        int c;
        while ((c = serial_getc()) >= 0) {
            shell_feed(c);
            got = 1;
        }
        if (!got) {
            cpu_wfi();
        }
    }
}
