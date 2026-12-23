/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the WCN6855 WLAN owner.
 */

#include "wcn_util.h"
#include "mk.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint64_t wcn_board_cpu_id(void);

uint64_t kernel_tic_ms(uint64_t unused) {
    (void)unused;
    long ms = mk_monotonic_ms();
    return ms > 0 ? (uint64_t)ms : 0;
}

void wcn_delay_us(unsigned microseconds) {
    if (microseconds == 0) {
        return;
    }
    if (microseconds >= 1000u) {
        unsigned long ticks = (microseconds + 999u) / 1000u;
        if (ticks == 0) {
            ticks = 1;
        }
        (void)mk_sleep_ticks(ticks);
        return;
    }
    /* Short MMIO settle delays: ~2 GHz AArch64, conservative loop. */
    volatile unsigned int n = microseconds * 200u;
    while (n--) {
        __asm__ volatile("nop");
    }
}

#define WCN_LOG_BYTES 4096u
#define WCN_LOG_LINE  512u

static char log_ring[WCN_LOG_BYTES];
static unsigned log_len;

static void log_append(const char *s, unsigned bytes) {
    if (!bytes) {
        return;
    }
    if (bytes >= WCN_LOG_BYTES) {
        s += bytes - (WCN_LOG_BYTES - 1);
        bytes = WCN_LOG_BYTES - 1;
    }
    if (log_len + bytes > WCN_LOG_BYTES - 1) {
        unsigned drop = log_len + bytes - (WCN_LOG_BYTES - 1);
        if (drop > log_len) {
            drop = log_len;
        }
        memmove(log_ring, log_ring + drop, log_len - drop);
        log_len -= drop;
    }
    memcpy(log_ring + log_len, s, bytes);
    log_len += bytes;
    log_ring[log_len] = 0;
}

void wcn_log(const char *format, ...) {
    char line[WCN_LOG_LINE];
    uint64_t ts = kernel_tic_ms(0);
    int used = snprintf(line, sizeof(line), "%u:", (unsigned)ts);
    va_list ap;

    if (used < 0) {
        return;
    }
    if (used > (int)sizeof(line) - 1) {
        used = (int)sizeof(line) - 1;
    }
    va_start(ap, format);
    int add = vsnprintf(line + used, sizeof(line) - (size_t)used, format, ap);
    va_end(ap);
    if (add > 0) {
        int room = (int)sizeof(line) - used - 1;
        if (add > room) {
            add = room;
        }
        used += add;
    }
    if (used < 1) {
        return;
    }
    /* Non-blocking console delivery (fd 1 maps to console async in libuser). */
    (void)mk_console_write_async(line, (unsigned long)used);
    log_append(line, (unsigned)used);
}

char *wcn_log_get(void) {
    char *out = malloc(log_len + 1);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, log_ring, log_len);
    out[log_len] = 0;
    return out;
}

static uint64_t random_state;
static uint64_t random_counter;

static uint64_t splitmix64(uint64_t x) {
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}

int wcn_random_bytes(uint8_t *out, unsigned bytes) {
    if (!out && bytes) {
        return -1;
    }
    if (!random_state) {
        uint64_t seed = (uint64_t)kernel_tic_ms(0);
        seed ^= (uint64_t)(uintptr_t)&seed;
        seed ^= (uint64_t)mk_getpid() << 32;
        seed ^= wcn_board_cpu_id() * 0x9e3779b97f4a7c15ULL;
        random_state = splitmix64(seed ? seed : 1u);
    }
    for (unsigned i = 0; i < bytes; i++) {
        random_state = splitmix64(random_state ^ ++random_counter);
        out[i] = (uint8_t)(random_state >> 24);
    }
    return 0;
}

int wcn_hex_is(const char *s, unsigned len) {
    if (s == NULL) {
        return 0;
    }
    for (unsigned i = 0; i < len; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) {
            return 0;
        }
    }
    return 1;
}

int wcn_ssid_is_valid(const char *ssid) {
    size_t len;
    if (ssid == NULL) {
        return 0;
    }
    len = strlen(ssid);
    if (len == 0 || len > 32) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)ssid[i];
        if (c < 0x20 || c == 0x7f || c == '"' || c == '\\') {
            return 0;
        }
    }
    return 1;
}

int wcn_credential_is_valid(const char *credential) {
    size_t len;
    if (credential == NULL) {
        return 0;
    }
    len = strlen(credential);
    if (!((len >= 8 && len <= 63) ||
          (len == 64 && wcn_hex_is(credential, 64)))) {
        return 0;
    }
    if (len == 64 && wcn_hex_is(credential, 64)) {
        return 1;
    }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)credential[i];
        if (c < 0x20 || c == 0x7f || c == '"' || c == '\\') {
            return 0;
        }
    }
    return 1;
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

int wcn_hex_decode(const char *s, uint8_t *out, unsigned bytes) {
    if (s == NULL || out == NULL || strlen(s) != (size_t)bytes * 2) {
        return -1;
    }
    for (unsigned i = 0; i < bytes; i++) {
        int hi = hex_value(s[i * 2]);
        int lo = hex_value(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return 0;
}

unsigned wcn_freq_channel(unsigned mhz) {
    if (mhz == 2484) {
        return 14;
    }
    if (mhz >= 2412 && mhz <= 2472) {
        return (mhz - 2412) / 5 + 1;
    }
    if (mhz >= 4910 && mhz <= 5895) {
        return (mhz - 5000) / 5;
    }
    return 0;
}

const char *wcn_hex(char *out, unsigned digits, uint64_t value) {
    static const char digits_hex[] = "0123456789abcdef";
    if (!out || !digits) {
        if (out) {
            out[0] = 0;
        }
        return out;
    }
    if (digits > 16) {
        digits = 16;
    }
    for (unsigned i = 0; i < digits; i++) {
        out[i] = digits_hex[(value >> (4 * (digits - 1 - i))) & 15];
    }
    out[digits] = 0;
    return out;
}

void wcn_format_mac(const uint8_t mac[6], char *out, size_t size) {
    static const uint8_t zero[6] = {0};
    if (out == NULL || size == 0) {
        return;
    }
    out[0] = 0;
    if (size < 18 || memcmp(mac, zero, sizeof(zero)) == 0) {
        return;
    }
    for (unsigned i = 0; i < 6; i++) {
        wcn_hex(out + i * 3, 2, mac[i]);
        if (i < 5) {
            out[i * 3 + 2] = ':';
        }
    }
    out[17] = 0;
}
