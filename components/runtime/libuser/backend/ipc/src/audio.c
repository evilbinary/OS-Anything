/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * audio.v1 user-space client.  The generated per-process device table picks
 * either a direct oa_audio_ops_t driver or the sound service IPC endpoint.
 * The public audio_* API stays a local function call either way; IPC sessions
 * attach one 16 KiB SHM page for PCM periods and status snapshots.
 */

#include "audio.h"
#include "audio_ops.h"
#include "audio_ipc.h"
#include "mk.h"
#include "oa_audio_app.generated.h"

#define OA_AUDIO_WEAK __attribute__((weak))

static int g_audio_call_ep;
static int g_audio_remote_ready;
static long g_audio_shm_id;
static unsigned int g_audio_shm_token;
static unsigned char *g_audio_shm;

static long audio_call(mk_msg_t *msg) {
    if (!msg || g_audio_call_ep <= 0) {
        return AUDIO_IPC_NO_DEVICE;
    }
    return mk_ipc_call(g_audio_call_ep, msg);
}

#include "audio_ipc_client.generated.h"

static const oa_audio_device_t *audio_device(void) {
    const oa_audio_app_config_t *cfg = &g_oa_audio_app_config;
    if (!cfg->devices || cfg->device_count == 0) {
        return 0;
    }
    return &cfg->devices[0];
}

static int audio_resolve_endpoint(const oa_audio_device_t *device) {
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->endpoint > 0 &&
        mk_cap_token(MK_CAP_OBJ_ENDPOINT, (unsigned int)device->endpoint) > 0) {
        return device->endpoint;
    }
    if (device->service) {
        service_cap_handle_t cap;
        int rc = oa_service_cap_request(device->service, 1, 0, &cap);
        if (rc == 0 && cap.binding == SERVICE_BINDING_IPC &&
            cap.endpoint > 0) {
            if (cap.cap != 0) {
                mk_ipc_bind_cap(cap.endpoint, cap.cap);
            }
            return cap.endpoint;
        }
    }
    return AUDIO_IPC_NO_DEVICE;
}

static int audio_remote_ensure(const oa_audio_device_t *device) {
    if (g_audio_remote_ready) {
        return 0;
    }
    int ep = audio_resolve_endpoint(device);
    if (ep <= 0) {
        return AUDIO_IPC_NO_DEVICE;
    }
    g_audio_call_ep = ep;
    if (g_audio_shm_id <= 0) {
        g_audio_shm_id =
            mk_shm_create(AUDIO_IPC_SHM_SIZE, MK_SHM_READ | MK_SHM_WRITE);
        if (g_audio_shm_id <= 0) {
            return AUDIO_IPC_NO_MEMORY;
        }
        long mapped = mk_shm_map(g_audio_shm_id, 0,
                                 MK_SHM_READ | MK_SHM_WRITE);
        if (mapped <= 0) {
            return AUDIO_IPC_NO_MEMORY;
        }
        g_audio_shm = (unsigned char *)(unsigned long)mapped;
    }
    if (g_audio_shm_token == 0) {
        long token = mk_cap_token(MK_CAP_OBJ_SHM, (unsigned int)g_audio_shm_id);
        if (token <= 0) {
            return AUDIO_IPC_NO_DEVICE;
        }
        g_audio_shm_token = (unsigned int)token;
    }
    long rc = audio_ipc_attach((unsigned long)AUDIO_IPC_MAGIC,
                               (unsigned long)AUDIO_IPC_VERSION,
                               g_audio_shm_token);
    if (rc < 0) {
        return (int)rc;
    }
    g_audio_remote_ready = 1;
    return 0;
}

OA_AUDIO_WEAK int audio_init(void) {
    const oa_audio_device_t *device = audio_device();
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->init ? device->ops->init() : -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)audio_ipc_init();
}

OA_AUDIO_WEAK int audio_poll(void) {
    const oa_audio_device_t *device = audio_device();
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->poll ? device->ops->poll() : -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)audio_ipc_poll();
}

OA_AUDIO_WEAK int audio_write(const void *pcm, unsigned int bytes) {
    const oa_audio_device_t *device = audio_device();
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->write
                   ? device->ops->write(pcm, bytes)
                   : -22;
    }
    if (!pcm || bytes == 0 || bytes > AUDIO_IPC_PCM_MAX || (bytes & 3u) != 0) {
        return -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    memcpy(g_audio_shm + AUDIO_IPC_PCM_OFFSET, pcm, bytes);
    return (int)audio_ipc_write(bytes);
}

OA_AUDIO_WEAK int audio_set_volume(unsigned int percent) {
    const oa_audio_device_t *device = audio_device();
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->set_volume
                   ? device->ops->set_volume(percent)
                   : -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)audio_ipc_set_volume(percent);
}

OA_AUDIO_WEAK int audio_drain(void) {
    const oa_audio_device_t *device = audio_device();
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->drain ? device->ops->drain() : -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)audio_ipc_drain();
}

OA_AUDIO_WEAK int audio_stop(void) {
    const oa_audio_device_t *device = audio_device();
    if (!device) {
        return AUDIO_IPC_NO_DEVICE;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->stop ? device->ops->stop() : -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    return (int)audio_ipc_stop();
}

OA_AUDIO_WEAK int audio_get_status(audio_status_t *out) {
    const oa_audio_device_t *device = audio_device();
    if (!device || !out) {
        return -22;
    }
    if (device->binding == OA_AUDIO_BINDING_DIRECT) {
        return device->ops && device->ops->get_status
                   ? device->ops->get_status(out)
                   : -22;
    }
    if (sizeof(audio_status_t) > AUDIO_IPC_STATUS_MAX) {
        return -22;
    }
    int rc = audio_remote_ensure(device);
    if (rc != 0) {
        return rc;
    }
    rc = (int)audio_ipc_get_status();
    if (rc < 0) {
        return rc;
    }
    memcpy(out, g_audio_shm + AUDIO_IPC_STATUS_OFFSET, sizeof(*out));
    return 0;
}
