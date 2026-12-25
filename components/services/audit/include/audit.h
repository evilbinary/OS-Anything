/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Audit core: append-only in-memory event ring with optional sink and
 * bounded JSONL formatting.  Audit never makes authorization decisions.
 */

#ifndef OA_AUDIT_H
#define OA_AUDIT_H

#include <stdint.h>

#include "oa_auth_types.h"

#define OA_AUDIT_MAX_EVENTS 64
#define OA_AUDIT_RESOURCE_MAX 64
#define OA_AUDIT_REASON_MAX 48

typedef enum {
    OA_AUDIT_INFO = 0,
    OA_AUDIT_WARN = 1,
    OA_AUDIT_SECURITY = 2
} oa_audit_level_t;

typedef enum {
    OA_AUDIT_RESULT_OK = 0,
    OA_AUDIT_RESULT_DENIED = 1,
    OA_AUDIT_RESULT_FAILED = 2
} oa_audit_result_t;

typedef struct {
    uint64_t timestamp_ms;
    uint32_t actor_uid;
    uint32_t actor_role;
    uint32_t session_id;
    int32_t pid;
    uint16_t level;
    uint16_t action;       /* oa_policy_action_t or internal event code */
    uint16_t result;       /* OA_AUDIT_RESULT_* */
    uint16_t reserved;
    uint32_t target_uid;   /* resource owner, optional */
    char resource[OA_AUDIT_RESOURCE_MAX];
    char reason[OA_AUDIT_REASON_MAX];
} oa_audit_event_t;

typedef struct {
    uint32_t has_level;
    uint32_t level;
    uint32_t has_actor_uid;
    uint32_t actor_uid;
    uint32_t has_action;
    uint16_t action;
    uint32_t has_result;
    uint16_t result;
    uint32_t has_session_id;
    uint32_t session_id;
} oa_audit_filter_t;

typedef void (*oa_audit_sink_fn)(void *ctx, const oa_audit_event_t *event);
typedef uint64_t (*oa_audit_clock_fn)(void *ctx);

/* Reset/initialize the audit ring.  store_path is reserved for file sink. */
int audit_init(const char *store_path);

/* Append one event.  Ring full overwrites oldest; returns 0 if accepted. */
int audit_emit(const oa_audit_event_t *event);

/*
 * Query events (oldest to newest) matching filter.  actor must be root or
 * admin; ordinary users are rejected here as well as at VFS/policy gates.
 */
int audit_query(const oa_principal_t *actor,
                const oa_audit_filter_t *filter,
                oa_audit_event_t *out, int max);

int audit_count(void);
void audit_clear(void);

/* Best-effort sink and timestamp hooks. */
void audit_set_sink(oa_audit_sink_fn sink, void *ctx);
void audit_set_clock(oa_audit_clock_fn clock, void *ctx);

/* Format one event as bounded JSON line (no trailing newline). */
int audit_format_json(const oa_audit_event_t *event, char *buf,
                      unsigned long cap);

#endif
