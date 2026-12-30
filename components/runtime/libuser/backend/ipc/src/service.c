/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 *
 * IPC service consumer: register/lookup/list over MK_EP_SERVICE.
 */

#include "mk.h"
#include "service.h"
#include "fs.h"
#include "libuser.h"

static void service_put_name(mk_msg_t *msg, int first, const char *name) {
    unsigned char *dst = (unsigned char *)&msg->words[first];
    unsigned long cap =
        (unsigned long)(MK_MSG_WORDS - first) * sizeof(unsigned long);
    unsigned long i = 0;
    while (name[i] && i + 1 < cap) {
        dst[i] = (unsigned char)name[i];
        i++;
    }
    dst[i] = 0;
}

long oa_service_register(const char *name, int version, int ep) {
    return oa_service_register_rights(name, version, ep, 0);
}

long oa_service_register_rights(const char *name, int version, int ep,
                                unsigned int rights);

long mk_service_register(const char *name, int version, int ep) {
    return mk_service_register_rights(name, version, ep, 0);
}

long mk_service_register_rights(const char *name, int version, int ep,
                                unsigned int rights) {
    if (!name || version <= 0 || ep <= 0 || (ep & ~0xffff) != 0 ||
        (rights & ~0xffffu) != 0) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_REGISTER;
    msg.words[0] = (unsigned long)(ep & 0xffff) |
                   ((unsigned long)(rights & 0xffffu) << 16);
    msg.words[1] = (unsigned long)version;
    service_put_name(&msg, 2, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long oa_service_register_rights(const char *name, int version, int ep,
                                unsigned int rights) {
    return mk_service_register_rights(name, version, ep, rights);
}

long oa_service_lookup(const char *name, int min_version, int *ep,
                       int *version) {
    return mk_service_lookup(name, min_version, ep, version);
}

long mk_service_lookup(const char *name, int min_version, int *ep,
                       int *version) {
    if (!name || min_version < 0 || !ep) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_LOOKUP;
    msg.words[0] = (unsigned long)min_version;
    msg.words[1] = 0;
    service_put_name(&msg, 2, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    *ep = (int)msg.words[0];
    if (version) {
        *version = (int)msg.words[1];
    }
    return 0;
}

static int g_service_derive_hook_ready;

static int service_derive_kernel(const service_cap_handle_t *parent,
                                 unsigned int rights,
                                 service_cap_handle_t *out) {
    if (!parent->cap) {
        return -1;
    }
    long token = mk_cap_derive(parent->cap, rights);
    if (token <= 0) {
        return (int)token;
    }
    *out = *parent;
    out->rights = rights;
    out->cap = (unsigned int)token;
    return 0;
}

int oa_service_cap_request(const char *name, int min_version,
                           unsigned int rights, service_cap_handle_t *out) {
    if (!name || min_version < 0 || !out) {
        return MK_EINVAL;
    }
    if (!g_service_derive_hook_ready) {
        service_cap_set_derive_hook(service_derive_kernel);
        g_service_derive_hook_ready = 1;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_LOOKUP;
    msg.words[0] = (unsigned long)min_version;
    msg.words[1] = (unsigned long)rights;
    service_put_name(&msg, 2, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return (int)rc;
    }
    if (msg.code < 0) {
        return (int)msg.code;
    }

    unsigned long i = 0;
    while (name[i] && i < SERVICE_ID_MAX) {
        out->interface_id[i] = name[i];
        i++;
    }
    out->interface_id[i] = 0;
    out->endpoint = (int)msg.words[0];
    out->version = (int)msg.words[1];
    out->rights = (unsigned int)msg.words[2];
    out->binding = (int)msg.words[3];
    out->ops = 0;
    out->ctx = 0;
    out->cap = (unsigned int)msg.words[5];
    if (out->cap != 0) {
        mk_ipc_bind_cap(out->endpoint, out->cap);
    }
    if (rights != 0 && (out->rights & rights) != rights) {
        return -1;
    }
    return 0;
}

int oa_service_open(const char *name, int min_version, unsigned int rights,
                    oa_iface_t *out) {
    if (!name || !out) {
        return MK_EINVAL;
    }
    const char *service_name = name;
    const void *stub_ops = 0;
    if (oa_str_eq(name, "fs.v1") || oa_str_eq(name, "vfs")) {
        service_name = "vfs";
        stub_ops = &fs_ipc_ops;
    } else if (oa_str_eq(name, "console.v1") || oa_str_eq(name, "console")) {
        service_name = "console";
        stub_ops = &console_ipc_ops;
    } else if (oa_str_eq(name, "clock.v1") || oa_str_eq(name, "clock")) {
        service_name = "clock";
        stub_ops = &clock_ipc_ops;
    } else {
        return -95;
    }

    service_cap_handle_t handle;
    int rc = oa_service_cap_request(service_name, min_version, rights,
                                    &handle);
    if (rc < 0) {
        return rc;
    }
    if (handle.binding != SERVICE_BINDING_IPC || handle.endpoint <= 0) {
        return -95;
    }
    rc = service_cap_bind(&handle, stub_ops,
                          (void *)(unsigned long)handle.endpoint, out);
    if (rc < 0) {
        return rc;
    }
    if (oa_str_eq(service_name, "console")) {
        mk_console_set_endpoint(handle.endpoint);
    } else if (oa_str_eq(service_name, "clock")) {
        mk_clock_set_endpoint(handle.endpoint);
    }
    return 0;
}

long mk_service_unregister(const char *name) {
    if (!name) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_UNREGISTER;
    service_put_name(&msg, 0, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long mk_service_stop(const char *name) {
    if (!name) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_STOP;
    service_put_name(&msg, 0, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    return (long)msg.code;
}

long mk_service_start(const char *name) {
    if (!name) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_START;
    service_put_name(&msg, 0, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long mk_service_restart(const char *name) {
    if (!name) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_RESTART;
    service_put_name(&msg, 0, name);
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    return (long)msg.words[0];
}

long mk_service_list(int index, char *name, unsigned long max,
                     int *version, int *ep) {
    if (index < 0 || !name || max == 0) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_LIST;
    msg.words[0] = (unsigned long)index;
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code == -2) {
        return 0;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }
    if (ep) {
        *ep = (int)(msg.words[0] & 0xffffUL);
    }
    if (version) {
        *version = (int)(msg.words[1] & 0xffffUL);
    }
    const unsigned char *src = (const unsigned char *)&msg.words[3];
    unsigned long cap = (MK_MSG_WORDS - 3) * sizeof(unsigned long);
    unsigned long i = 0;
    while (i < cap && i + 1 < max && src[i]) {
        name[i] = (char)src[i];
        i++;
    }
    name[i] = 0;
    return 1;
}

long mk_service_list_info(int index, service_info_t *out) {
    if (index < 0 || !out) {
        return MK_EINVAL;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = MK_OP_SERVICE_LIST;
    msg.words[0] = (unsigned long)index;
    long rc = mk_ipc_call(MK_EP_SERVICE, &msg);
    if (rc < 0) {
        return rc;
    }
    if (msg.code < 0) {
        return (long)msg.code;
    }

    out->endpoint = (int)(msg.words[0] & 0xffffUL);
    out->owner = (int)((msg.words[0] >> 16) & 0xffffUL);
    out->version = (int)(msg.words[1] & 0xffffUL);
    out->binding = (int)((msg.words[1] >> 16) & 0xffUL);
    out->state = (int)((msg.words[1] >> 24) & 0xffUL);
    out->rights = (unsigned int)msg.words[2];
    out->ops = 0;
    out->ctx = 0;
    const unsigned char *src = (const unsigned char *)&msg.words[3];
    unsigned long cap = (MK_MSG_WORDS - 3) * sizeof(unsigned long);
    unsigned long i = 0;
    while (i < cap && i < SERVICE_ID_MAX && src[i]) {
        out->interface_id[i] = (char)src[i];
        i++;
    }
    out->interface_id[i] = 0;
    return 0;
}

long mk_cap_grant(int target_pid, int ep, unsigned int rights) {
    return mk_syscall6(MK_SYS_CAP_GRANT, (long)target_pid, (long)ep,
                       (long)rights, 0, 0, 0);
}

long mk_cap_revoke(int target_pid, int ep) {
    return mk_syscall6(MK_SYS_CAP_REVOKE, (long)target_pid, (long)ep,
                       0, 0, 0, 0);
}

long mk_cap_revoke_endpoint(int ep) {
    return mk_syscall6(MK_SYS_CAP_REVOKE_EP, (long)ep, 0, 0, 0, 0, 0);
}

long mk_cap_derive(unsigned int parent, unsigned int rights) {
    return mk_syscall6(MK_SYS_CAP_DERIVE, (long)parent, (long)rights,
                       0, 0, 0, 0);
}

long mk_cap_revoke_token(unsigned int token) {
    return mk_syscall6(MK_SYS_CAP_REVOKE_TOKEN, (long)token, 0, 0, 0, 0, 0);
}

long mk_endpoint_owner(int ep) {
    return mk_syscall6(MK_SYS_EP_OWNER, (long)ep, 0, 0, 0, 0, 0);
}
