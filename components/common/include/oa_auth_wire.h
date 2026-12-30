/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-25
 *
 * Compact wire protocol shared by EL0 identity/policy/audit services and
 * their clients.  Requests/responses stay inside oa_ipc_msg_t.words[10]; strings
 * are packed as fixed byte windows (NUL terminated) instead of user pointers.
 */

#ifndef OA_AUTH_WIRE_H
#define OA_AUTH_WIRE_H

#include <stdint.h>

#define OA_WIRE_WORDS 10

/* Identity service (OA_EP_IDENTITY). */
#define OA_IDW_OP_AUTHENTICATE 1
#define OA_IDW_OP_SESSION_GET 2
#define OA_IDW_OP_SESSION_LOCK 3
#define OA_IDW_OP_SESSION_UNLOCK 4
#define OA_IDW_OP_SESSION_LOGOUT 5
#define OA_IDW_OP_USER_CREATE 6
#define OA_IDW_OP_USER_SET_PIN 7
#define OA_IDW_OP_RELOAD 8
#define OA_IDW_OP_USER_LIST 9
#define OA_IDW_OP_SESSION_SWITCH 10

/* Policy service (OA_EP_POLICY). */
#define OA_PLW_OP_CHECK 1

/* Audit service (OA_EP_AUDIT). */
#define OA_AUW_OP_EMIT 1
#define OA_AUW_OP_COUNT 2
#define OA_AUW_OP_LAST 3

/* Login/session manager service (OA_EP_LOGIN). */
#define OA_LGW_OP_LOGIN 1
#define OA_LGW_OP_LOCK 2
#define OA_LGW_OP_UNLOCK 3
#define OA_LGW_OP_LOGOUT 4
#define OA_LGW_OP_STATUS 5
#define OA_LGW_OP_SWITCH 6

#define OA_LGW_STATE_IDLE 0
#define OA_LGW_STATE_ACTIVE 1
#define OA_LGW_STATE_LOCKED 2

#define OA_AUTH_LEVEL_INFO 0
#define OA_AUTH_LEVEL_WARN 1
#define OA_AUTH_LEVEL_SECURITY 2
#define OA_AUTH_RESULT_OK 0
#define OA_AUTH_RESULT_DENIED 1
#define OA_AUTH_RESULT_FAILED 2

/* Shared audit action codes for login/session lifecycle events. */
#define OA_AUTH_EVENT_LOGIN_OK 100
#define OA_AUTH_EVENT_LOGIN_FAIL 101
#define OA_AUTH_EVENT_SESSION_LOCK 102
#define OA_AUTH_EVENT_SESSION_UNLOCK 103
#define OA_AUTH_EVENT_SESSION_END 104
#define OA_AUTH_EVENT_ACCOUNT_CREATE 105
#define OA_AUTH_EVENT_PIN_CHANGE 106
#define OA_AUTH_EVENT_POLICY_DENY 107
#define OA_AUTH_EVENT_GUEST_START 108
#define OA_AUTH_EVENT_SESSION_SWITCH 109

static inline void oa_wire_put_text(unsigned long *words, unsigned int first,
                                    unsigned int nwords, const char *text) {
    unsigned char *dst = (unsigned char *)&words[first];
    unsigned int bytes = nwords * (unsigned int)sizeof(unsigned long);
    unsigned int i = 0;
    if (text) {
        while (i + 1 < bytes && text[i]) {
            dst[i] = (unsigned char)text[i];
            i++;
        }
    }
    while (i < bytes) {
        dst[i++] = 0;
    }
}

static inline void oa_wire_get_text(const unsigned long *words,
                                    unsigned int first, unsigned int nwords,
                                    char *out, unsigned int cap) {
    const unsigned char *src = (const unsigned char *)&words[first];
    unsigned int bytes = nwords * (unsigned int)sizeof(unsigned long);
    unsigned int i = 0;
    if (!out || cap == 0) {
        return;
    }
    while (i + 1 < cap && i < bytes && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
}

#endif
