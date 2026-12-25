/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Audit core implementation: fixed event ring + JSONL formatter.
 */

#include "audit.h"

#include <string.h>

static oa_audit_event_t g_events[OA_AUDIT_MAX_EVENTS];
static int g_head;
static int g_count;
static oa_audit_sink_fn g_sink;
static void *g_sink_ctx;
static oa_audit_clock_fn g_clock;
static void *g_clock_ctx;

int audit_init(const char *store_path) {
    (void)store_path;
    memset(g_events, 0, sizeof(g_events));
    g_head = 0;
    g_count = 0;
    g_sink = 0;
    g_sink_ctx = 0;
    g_clock = 0;
    g_clock_ctx = 0;
    return OA_AUTH_OK;
}

void audit_set_sink(oa_audit_sink_fn sink, void *ctx) {
    g_sink = sink;
    g_sink_ctx = ctx;
}

void audit_set_clock(oa_audit_clock_fn clock, void *ctx) {
    g_clock = clock;
    g_clock_ctx = ctx;
}

void audit_clear(void) {
    memset(g_events, 0, sizeof(g_events));
    g_head = 0;
    g_count = 0;
}

int audit_count(void) {
    return g_count;
}

int audit_emit(const oa_audit_event_t *event) {
    if (!event) {
        return OA_AUTH_EINVAL;
    }
    oa_audit_event_t copy = *event;
    if (copy.timestamp_ms == 0 && g_clock) {
        copy.timestamp_ms = g_clock(g_clock_ctx);
    }
    copy.resource[OA_AUDIT_RESOURCE_MAX - 1] = 0;
    copy.reason[OA_AUDIT_REASON_MAX - 1] = 0;
    g_events[g_head] = copy;
    g_head = (g_head + 1) % OA_AUDIT_MAX_EVENTS;
    if (g_count < OA_AUDIT_MAX_EVENTS) {
        g_count++;
    }
    if (g_sink) {
        g_sink(g_sink_ctx, &g_events[(g_head + OA_AUDIT_MAX_EVENTS - 1) %
                                     OA_AUDIT_MAX_EVENTS]);
    }
    return OA_AUTH_OK;
}

static int filter_match(const oa_audit_filter_t *filter,
                        const oa_audit_event_t *event) {
    if (!filter) {
        return 1;
    }
    if (filter->has_level && event->level != filter->level) {
        return 0;
    }
    if (filter->has_actor_uid && event->actor_uid != filter->actor_uid) {
        return 0;
    }
    if (filter->has_action && event->action != filter->action) {
        return 0;
    }
    if (filter->has_result && event->result != filter->result) {
        return 0;
    }
    if (filter->has_session_id &&
        event->session_id != filter->session_id) {
        return 0;
    }
    return 1;
}

int audit_query(const oa_principal_t *actor,
                const oa_audit_filter_t *filter,
                oa_audit_event_t *out, int max) {
    if (!actor || max < 0 || (max > 0 && !out)) {
        return OA_AUTH_EINVAL;
    }
    if (actor->uid != OA_UID_ROOT && actor->role != OA_ROLE_ADMIN) {
        return OA_AUTH_EPERM;
    }
    if (g_count == 0 || max == 0) {
        return 0;
    }
    int start = g_count < OA_AUDIT_MAX_EVENTS ? 0 : g_head;
    int written = 0;
    for (int i = 0; i < g_count && written < max; i++) {
        int index = (start + i) % OA_AUDIT_MAX_EVENTS;
        if (filter_match(filter, &g_events[index])) {
            out[written++] = g_events[index];
        }
    }
    return written;
}

typedef struct {
    char *buf;
    unsigned long cap;
    unsigned long len;
    int overflow;
} json_writer_t;

static void jw_char(json_writer_t *w, char c) {
    if (w->len + 1 < w->cap) {
        w->buf[w->len++] = c;
    } else {
        w->overflow = 1;
    }
}

static void jw_text(json_writer_t *w, const char *text) {
    if (!text) {
        return;
    }
    while (*text) {
        jw_char(w, *text++);
    }
}

static void jw_u64(json_writer_t *w, uint64_t value) {
    char digits[24];
    int n = 0;
    if (value == 0) {
        jw_char(w, '0');
        return;
    }
    while (value > 0 && n < (int)sizeof(digits)) {
        digits[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        jw_char(w, digits[--n]);
    }
}

static void jw_string(json_writer_t *w, const char *text) {
    jw_char(w, '"');
    if (text) {
        for (unsigned long i = 0; text[i]; i++) {
            unsigned char c = (unsigned char)text[i];
            if (c == '"' || c == '\\') {
                jw_char(w, '\\');
                jw_char(w, (char)c);
            } else if (c == '\n') {
                jw_text(w, "\\n");
            } else if (c == '\r') {
                jw_text(w, "\\r");
            } else if (c == '\t') {
                jw_text(w, "\\t");
            } else if (c < 0x20) {
                jw_text(w, "\\u00");
                const char *hex = "0123456789abcdef";
                jw_char(w, hex[(c >> 4) & 0xf]);
                jw_char(w, hex[c & 0xf]);
            } else {
                jw_char(w, (char)c);
            }
        }
    }
    jw_char(w, '"');
}

int audit_format_json(const oa_audit_event_t *event, char *buf,
                      unsigned long cap) {
    if (!event || !buf || cap == 0) {
        return OA_AUTH_EINVAL;
    }
    json_writer_t w;
    w.buf = buf;
    w.cap = cap;
    w.len = 0;
    w.overflow = 0;
    buf[0] = 0;

    jw_text(&w, "{\"ts\":");
    jw_u64(&w, event->timestamp_ms);
    jw_text(&w, ",\"level\":");
    jw_u64(&w, event->level);
    jw_text(&w, ",\"actor_uid\":");
    jw_u64(&w, event->actor_uid);
    jw_text(&w, ",\"actor_role\":");
    jw_u64(&w, event->actor_role);
    jw_text(&w, ",\"session_id\":");
    jw_u64(&w, event->session_id);
    jw_text(&w, ",\"pid\":");
    if (event->pid < 0) {
        jw_char(&w, '-');
        jw_u64(&w, (uint64_t)(-(int64_t)event->pid));
    } else {
        jw_u64(&w, (uint64_t)event->pid);
    }
    jw_text(&w, ",\"action\":");
    jw_u64(&w, event->action);
    jw_text(&w, ",\"result\":");
    jw_u64(&w, event->result);
    jw_text(&w, ",\"target_uid\":");
    jw_u64(&w, event->target_uid);
    jw_text(&w, ",\"resource\":");
    jw_string(&w, event->resource);
    jw_text(&w, ",\"reason\":");
    jw_string(&w, event->reason);
    jw_char(&w, '}');
    buf[w.len] = 0;
    return (int)w.len;
}
