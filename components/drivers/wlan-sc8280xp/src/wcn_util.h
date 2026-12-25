/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared helpers for the WCN6855 WLAN owner, ported from the Q8B EwokOS
 * reference (wcn_util.h) with OS-Anything log/clock/delay hooks.
 */

#ifndef OA_WCN_UTIL_H
#define OA_WCN_UTIL_H

#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__)
void wcn_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
#else
void wcn_log(const char *format, ...);
#endif

/* Copy of the in-process log ring (caller frees); may be unused by EL0. */
char *wcn_log_get(void);

/* Hold console delivery while the WCN boot window is timing-critical. */
void wcn_log_defer_begin(void);
int wcn_log_defer_active(void);
void wcn_log_append_raw(const char *s, unsigned bytes);
void wcn_log_flush_deferred(void);
/* Blocking log line: flushes the console queue before the reset window. */
void wcn_log_sync(const char *msg);

/* Monotonic milliseconds, matching the reference kernel_tic_ms(0). */
uint64_t kernel_tic_ms(uint64_t unused);

/* Delay helper: tick sleep for >= 1 ms, short poll loop below that. */
void wcn_delay_us(unsigned microseconds);

/* Return zero only when the platform entropy source filled the buffer. */
int wcn_random_bytes(uint8_t *out, unsigned bytes);

int wcn_hex_is(const char *s, unsigned len);
int wcn_ssid_is_valid(const char *ssid);
int wcn_credential_is_valid(const char *credential);
int wcn_hex_decode(const char *s, uint8_t *out, unsigned bytes);
unsigned wcn_freq_channel(unsigned mhz);
void wcn_format_mac(const uint8_t mac[6], char *out, size_t size);
const char *wcn_hex(char *out, unsigned digits, uint64_t value);

#endif /* OA_WCN_UTIL_H */
