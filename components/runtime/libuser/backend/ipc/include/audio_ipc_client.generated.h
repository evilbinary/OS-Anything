/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-14
 *
 * Generated from audio.ipc; do not edit.
 */

#include "oa_ipc.h"
#include "audio_ipc.h"

#include "audio_ipc_wire.generated.h"

long audio_ipc_attach(unsigned long magic, unsigned long version, unsigned int cap) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_attach(&msg, magic, version, cap);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long audio_ipc_init(void) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_init(&msg);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long audio_ipc_poll(void) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_poll(&msg);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long audio_ipc_write(unsigned int bytes) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_write(&msg, bytes);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long audio_ipc_set_volume(unsigned int percent) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_set_volume(&msg, percent);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long audio_ipc_drain(void) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_drain(&msg);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long audio_ipc_stop(void) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_stop(&msg);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long audio_ipc_get_status(void) {
    oa_ipc_msg_t msg;
    audio_ipc_encode_get_status(&msg);
    long rc = audio_call(&msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}
