/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Host tests for audit core: append ring, query filters, permissions,
 * sink/clock hooks and bounded JSONL formatting.
 */

#include <stdio.h>
#include <string.h>

#include "audit.h"

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static oa_principal_t actor_of(uint32_t uid, uint32_t role) {
    oa_principal_t actor;
    actor.uid = uid;
    actor.role = role;
    actor.session_id = 1;
    return actor;
}

static oa_audit_event_t event_of(uint16_t action, uint16_t result,
                                 uint16_t level, uint32_t actor_uid) {
    oa_audit_event_t event;
    memset(&event, 0, sizeof(event));
    event.timestamp_ms = 111;
    event.actor_uid = actor_uid;
    event.actor_role = OA_ROLE_STANDARD;
    event.session_id = 7;
    event.pid = 42;
    event.level = level;
    event.action = action;
    event.result = result;
    event.target_uid = 1001;
    snprintf(event.resource, sizeof(event.resource), "user:1001");
    snprintf(event.reason, sizeof(event.reason), "test");
    return event;
}

static int g_sink_count;
static oa_audit_event_t g_sink_last;

static void sink_capture(void *ctx, const oa_audit_event_t *event) {
    (void)ctx;
    g_sink_count++;
    g_sink_last = *event;
}

static uint64_t clock_fixed(void *ctx) {
    return *(uint64_t *)ctx;
}

static void test_emit_query(void) {
    CHECK(audit_init(0) == OA_AUTH_OK);
    CHECK(audit_count() == 0);
    CHECK(audit_emit(0) == OA_AUTH_EINVAL);

    oa_principal_t root = actor_of(OA_UID_ROOT, OA_ROLE_STANDARD);
    oa_principal_t admin = actor_of(1000, OA_ROLE_ADMIN);
    oa_principal_t standard = actor_of(1001, OA_ROLE_STANDARD);
    oa_audit_event_t out[8];
    CHECK(audit_query(0, 0, out, 8) == OA_AUTH_EINVAL);
    CHECK(audit_query(&admin, 0, 0, 8) == OA_AUTH_EINVAL);
    CHECK(audit_query(&admin, 0, out, -1) == OA_AUTH_EINVAL);
    CHECK(audit_query(&standard, 0, out, 8) == OA_AUTH_EPERM);
    CHECK(audit_query(&admin, 0, out, 8) == 0);
    CHECK(audit_query(&admin, 0, out, 0) == 0);

    oa_audit_event_t login_ok = event_of(10, OA_AUDIT_RESULT_OK,
                                         OA_AUDIT_INFO, 0);
    login_ok.session_id = 0;
    login_ok.target_uid = 1000;
    snprintf(login_ok.resource, sizeof(login_ok.resource), "/");
    snprintf(login_ok.reason, sizeof(login_ok.reason), "login ok");
    CHECK(audit_emit(&login_ok) == OA_AUTH_OK);
    CHECK(audit_count() == 1);

    oa_audit_event_t login_fail = event_of(10, OA_AUDIT_RESULT_FAILED,
                                           OA_AUDIT_SECURITY, 1000);
    snprintf(login_fail.reason, sizeof(login_fail.reason), "wrong_pin");
    CHECK(audit_emit(&login_fail) == OA_AUTH_OK);

    oa_audit_event_t account = event_of(20, OA_AUDIT_RESULT_OK,
                                        OA_AUDIT_INFO, 1000);
    snprintf(account.resource, sizeof(account.resource), "user:1002");
    snprintf(account.reason, sizeof(account.reason), "created");
    CHECK(audit_emit(&account) == OA_AUTH_OK);
    CHECK(audit_count() == 3);

    CHECK(audit_query(&standard, 0, out, 8) == OA_AUTH_EPERM);
    int n = audit_query(&root, 0, out, 8);
    CHECK(n == 3);
    CHECK(out[0].action == 10 && out[0].session_id == 0);
    CHECK(out[1].action == 10 && out[1].session_id == 7);
    CHECK(out[2].action == 20);
    CHECK(audit_query(&admin, 0, out, 8) == 3);

    oa_audit_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    filter.has_action = 1;
    filter.action = 10;
    CHECK(audit_query(&admin, &filter, out, 8) == 2);
    filter.action = 20;
    CHECK(audit_query(&admin, &filter, out, 8) == 1);
    filter.action = 99;
    CHECK(audit_query(&admin, &filter, out, 8) == 0);

    memset(&filter, 0, sizeof(filter));
    filter.has_result = 1;
    filter.result = OA_AUDIT_RESULT_FAILED;
    CHECK(audit_query(&admin, &filter, out, 8) == 1);
    CHECK(out[0].reason[0] == 'w');
    filter.result = OA_AUDIT_RESULT_OK;
    CHECK(audit_query(&admin, &filter, out, 8) == 2);

    memset(&filter, 0, sizeof(filter));
    filter.has_level = 1;
    filter.level = OA_AUDIT_SECURITY;
    CHECK(audit_query(&admin, &filter, out, 8) == 1);
    CHECK(out[0].result == OA_AUDIT_RESULT_FAILED);

    memset(&filter, 0, sizeof(filter));
    filter.has_actor_uid = 1;
    filter.actor_uid = 1000;
    CHECK(audit_query(&admin, &filter, out, 8) == 2);
    filter.actor_uid = 0;
    CHECK(audit_query(&admin, &filter, out, 8) == 1);

    memset(&filter, 0, sizeof(filter));
    filter.has_session_id = 1;
    filter.session_id = 7;
    CHECK(audit_query(&admin, &filter, out, 8) == 2);
    filter.session_id = 0;
    CHECK(audit_query(&admin, &filter, out, 8) == 1);

    CHECK(audit_query(&admin, 0, out, 2) == 2);
    CHECK(out[0].action == 10 && out[1].session_id == 7);

    char line[512];
    int len = audit_format_json(&login_fail, line, sizeof(line));
    CHECK(len > 0);
    CHECK(strstr(line, "\"ts\":111") != 0);
    CHECK(strstr(line, "\"action\":10") != 0);
    CHECK(strstr(line, "\"result\":2") != 0);
    CHECK(strstr(line, "\"reason\":\"wrong_pin\"") != 0);

    oa_audit_event_t special = event_of(30, OA_AUDIT_RESULT_DENIED,
                                        OA_AUDIT_SECURITY, 1000);
    special.timestamp_ms = 99;
    snprintf(special.resource, sizeof(special.resource), "x\"y");
    snprintf(special.reason, sizeof(special.reason), "a\"b\\c\n");
    len = audit_format_json(&special, line, sizeof(line));
    CHECK(len > 0);
    CHECK(strstr(line, "\"resource\":\"x\\\"y\"") != 0);
    CHECK(strstr(line, "\"reason\":\"a\\\"b\\\\c\\n\"") != 0);

    char small[8];
    memset(small, 'X', sizeof(small));
    len = audit_format_json(&login_fail, small, sizeof(small));
    CHECK(len > 0);
    CHECK(small[0] == '{');
    CHECK(small[sizeof(small) - 1] == 0);
    CHECK(audit_format_json(0, line, sizeof(line)) == OA_AUTH_EINVAL);
    CHECK(audit_format_json(&login_fail, 0, sizeof(line)) ==
          OA_AUTH_EINVAL);
    CHECK(audit_format_json(&login_fail, line, 0) == OA_AUTH_EINVAL);
}

static void test_hooks_and_ring(void) {
    CHECK(audit_init(0) == OA_AUTH_OK);
    g_sink_count = 0;
    memset(&g_sink_last, 0, sizeof(g_sink_last));
    uint64_t fixed = 4242;
    audit_set_clock(clock_fixed, &fixed);
    audit_set_sink(sink_capture, 0);

    oa_audit_event_t event = event_of(40, OA_AUDIT_RESULT_OK,
                                      OA_AUDIT_INFO, 1000);
    event.timestamp_ms = 0;
    snprintf(event.resource, sizeof(event.resource), "hello");
    CHECK(audit_emit(&event) == OA_AUTH_OK);
    CHECK(g_sink_count == 1);
    CHECK(g_sink_last.timestamp_ms == 4242);
    CHECK(strcmp(g_sink_last.resource, "hello") == 0);
    CHECK(audit_count() == 1);

    oa_principal_t admin = actor_of(1000, OA_ROLE_ADMIN);
    oa_audit_event_t out[64];
    CHECK(audit_query(&admin, 0, out, 8) == 1);
    CHECK(out[0].timestamp_ms == 4242);

    /* Arrays without NUL are normalized on ingest. */
    oa_audit_event_t raw = event;
    raw.timestamp_ms = 1;
    memset(raw.resource, 'R', sizeof(raw.resource));
    memset(raw.reason, 'S', sizeof(raw.reason));
    CHECK(audit_emit(&raw) == OA_AUTH_OK);
    CHECK(g_sink_count == 2);
    CHECK(audit_query(&admin, 0, out, 8) == 2);
    CHECK(out[1].resource[OA_AUDIT_RESOURCE_MAX - 1] == 0);
    CHECK(out[1].reason[OA_AUDIT_REASON_MAX - 1] == 0);

    /* Ring overwrite keeps the newest OA_AUDIT_MAX_EVENTS in order. */
    CHECK(audit_init(0) == OA_AUTH_OK);
    CHECK(audit_count() == 0);
    for (int i = 0; i < 70; i++) {
        oa_audit_event_t item = event_of((uint16_t)i,
                                         OA_AUDIT_RESULT_OK,
                                         OA_AUDIT_INFO, OA_UID_ROOT);
        item.pid = i;
        CHECK(audit_emit(&item) == OA_AUTH_OK);
    }
    CHECK(audit_count() == OA_AUDIT_MAX_EVENTS);
    int n = audit_query(&admin, 0, out, OA_AUDIT_MAX_EVENTS);
    CHECK(n == OA_AUDIT_MAX_EVENTS);
    if (n == OA_AUDIT_MAX_EVENTS) {
        CHECK(out[0].action == 6);
        CHECK(out[0].pid == 6);
        CHECK(out[63].action == 69);
        CHECK(out[63].pid == 69);
    }
    oa_audit_filter_t filter;
    memset(&filter, 0, sizeof(filter));
    filter.has_action = 1;
    filter.action = 5;
    CHECK(audit_query(&admin, &filter, out, OA_AUDIT_MAX_EVENTS) == 0);
    filter.action = 6;
    CHECK(audit_query(&admin, &filter, out, OA_AUDIT_MAX_EVENTS) == 1);
    filter.action = 69;
    CHECK(audit_query(&admin, &filter, out, OA_AUDIT_MAX_EVENTS) == 1);

    audit_clear();
    CHECK(audit_count() == 0);
    CHECK(audit_query(&admin, 0, out, 8) == 0);
}

int main(void) {
    test_emit_query();
    test_hooks_and_ring();
    if (failures) {
        printf("audit tests: %d failure(s)\n", failures);
        return 1;
    }
    printf("audit tests: all passed\n");
    return 0;
}
