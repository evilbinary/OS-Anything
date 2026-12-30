/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * IPC client for the SC8280XP USB/touch input service.  xserver links this
 * input.v1 provider; the usb process owns xHCI/HID and the Himax
 * touchscreen and exposes them over the shared input IPC endpoint.
 */

#include "input.h"
#include "input_ipc.h"

#include "runtime.h"
#include "service_client.h"

static int g_bound;
static int g_endpoint;
static int g_kb_ready;
static int g_mouse_ready;
static unsigned long g_pending;

static int bind_endpoint(int endpoint) {
    long token = rt_cap_token(OA_CAP_OBJ_ENDPOINT, (unsigned int)endpoint);
    if (token <= 0) {
        return -2;
    }
    rt_ipc_bind_cap((unsigned int)endpoint, (unsigned int)token);
    g_endpoint = endpoint;
    g_bound = 1;
    return 0;
}

static int ensure_bound(void) {
    if (g_bound) {
        return 0;
    }
    /* Prefer service discovery so endpoint allocation stays in the profile's
     * AssemblyPlan; keep the default endpoint for early-boot fallback. */
    service_cap_handle_t handle;
    int rc = oa_service_cap_request(OA_INPUT_IPC_SERVICE_NAME, 1, 0, &handle);
    if (rc == 0 && handle.endpoint > 0 && handle.cap != 0) {
        g_endpoint = handle.endpoint;
        g_bound = 1;
        return 0;
    }
    return bind_endpoint(OA_INPUT_IPC_DEFAULT_ENDPOINT);
}

static long input_call(oa_ipc_msg_t *msg) {
    if (ensure_bound() != 0) {
        return -2;
    }
    long rc = -11;
    /* The USB service also handles block I/O; never block xserver for
     * seconds waiting for an input reply.  Fail this poll quickly and retry
     * on the next xserver loop tick. */
    for (int i = 0; i < 8; i++) {
        rc = rt_ipc_call(g_endpoint, msg);
        if (rc != -11 && rc != -32) {
            return rc;
        }
        rt_sleep_ticks(1);
    }
    return rc;
}

int input_init(void) {
    return ensure_bound();
}

int input_poll(void) {
    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_INPUT_IPC_OP_POLL;
    long rc = input_call(&msg);
    if (rc < 0 || msg.code < 0) {
        return 0;
    }
    g_kb_ready = (int)msg.words[OA_INPUT_IPC_WORD_KB_READY];
    g_mouse_ready = (int)msg.words[OA_INPUT_IPC_WORD_MOUSE_READY];
    g_pending = msg.words[OA_INPUT_IPC_WORD_PENDING];
    return (int)g_pending;
}

int input_read(input_event_t *out) {
    if (!out || g_pending == 0) {
        return 0;
    }
    oa_ipc_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_INPUT_IPC_OP_READ;
    long rc = input_call(&msg);
    if (rc < 0 || msg.code <= 0) {
        g_pending = 0;
        return 0;
    }
    out->type = (unsigned int)msg.words[OA_INPUT_IPC_WORD_TYPE];
    out->code = (unsigned int)msg.words[OA_INPUT_IPC_WORD_CODE];
    out->value = (int)(long)msg.words[OA_INPUT_IPC_WORD_VALUE];
    out->x = (int)(long)msg.words[OA_INPUT_IPC_WORD_X];
    out->y = (int)(long)msg.words[OA_INPUT_IPC_WORD_Y];
    out->wheel = (int)(long)msg.words[OA_INPUT_IPC_WORD_WHEEL];
    if (g_pending > 0) {
        g_pending--;
    }
    return 1;
}

int input_keyboard_ready(void) {
    return g_kb_ready;
}

int input_mouse_ready(void) {
    return g_mouse_ready;
}
