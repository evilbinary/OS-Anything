/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "service_cap.h"
#include "service_server.h"
#include "service_wire.h"

static void msg_get_id(const service_msg_t *msg, int first,
                       char *out, int max) {
    const unsigned char *src = (const unsigned char *)&msg->words[first];
    int cap = (SERVICE_MSG_WORDS - first) * (int)sizeof(unsigned long);
    int i = 0;
    while (i < cap && i + 1 < max && src[i]) {
        out[i] = (char)src[i];
        i++;
    }
    out[i] = 0;
}

static void msg_put_id(service_msg_t *msg, int first, const char *id) {
    unsigned char *dst = (unsigned char *)&msg->words[first];
    unsigned long cap =
        (unsigned long)(SERVICE_MSG_WORDS - first) * sizeof(unsigned long);
    unsigned long i = 0;
    while (id[i] && i + 1 < cap) {
        dst[i] = (unsigned char)id[i];
        i++;
    }
    dst[i] = 0;
}

static void revoke_grants_ex(service_server_t *srv, int endpoint,
                             int revoke_object);
static void revoke_grants(service_server_t *srv, int endpoint);

static int word_to_int(unsigned long w, int *out) {
    if (w > 0x7fffffffUL) {
        return 0;
    }
    *out = (int)w;
    return 1;
}

static int word_to_u32(unsigned long w, unsigned int *out) {
    if (w > 0xffffffffUL) {
        return 0;
    }
    *out = (unsigned int)w;
    return 1;
}

static void reap_dead(service_server_t *srv) {
    if (!srv->hooks.endpoint_owner) {
        return;
    }
    service_registry_t *reg = &srv->svc->registry;
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        service_entry_t *entry = &reg->entries[i];
        if (!entry->used || entry->binding != SERVICE_BINDING_IPC ||
            entry->endpoint <= 0) {
            continue;
        }
        int owner = srv->hooks.endpoint_owner(srv->hooks.ctx, entry->endpoint);
        if (owner != entry->owner) {
            /* If the endpoint was already reused by a live provider, keep its
             * new endpoint cap; only the old service grants are stale. */
            revoke_grants_ex(srv, entry->endpoint, owner <= 0);
            service_registry_unregister(reg, entry->interface_id,
                                        entry->owner);
        }
    }
}

static int id_same(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int entry_endpoint(service_server_t *srv, const char *interface_id) {
    service_registry_t *reg = &srv->svc->registry;
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        service_entry_t *entry = &reg->entries[i];
        if (entry->used && entry->binding == SERVICE_BINDING_IPC &&
            id_same(entry->interface_id, interface_id)) {
            return entry->endpoint;
        }
    }
    return 0;
}

static void revoke_grants_ex(service_server_t *srv, int endpoint,
                             int revoke_object) {
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        service_grant_t *grant = &srv->grants[i];
        if (grant->consumer <= 0 || grant->endpoint != endpoint) {
            continue;
        }
        if (srv->hooks.revoke) {
            (void)srv->hooks.revoke(srv->hooks.ctx, grant->consumer,
                                    grant->endpoint, grant->rights);
        }
        grant->consumer = 0;
        grant->endpoint = 0;
        grant->rights = 0;
    }
    if (revoke_object && srv->hooks.revoke_endpoint) {
        (void)srv->hooks.revoke_endpoint(srv->hooks.ctx, endpoint);
    }
}

static void revoke_grants(service_server_t *srv, int endpoint) {
    revoke_grants_ex(srv, endpoint, 1);
}

static int record_grant(service_server_t *srv, int consumer, int endpoint,
                        unsigned int rights) {
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        service_grant_t *grant = &srv->grants[i];
        if (grant->consumer == consumer && grant->endpoint == endpoint) {
            grant->rights = rights;
            return 0;
        }
    }
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        service_grant_t *grant = &srv->grants[i];
        if (grant->consumer == 0) {
            grant->consumer = consumer;
            grant->endpoint = endpoint;
            grant->rights = rights;
            return 0;
        }
    }
    return -12;
}

static void reap_grants(service_server_t *srv) {
    if (!srv || !srv->hooks.alive) {
        return;
    }
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        service_grant_t *grant = &srv->grants[i];
        if (grant->consumer <= 0 ||
            srv->hooks.alive(srv->hooks.ctx, grant->consumer)) {
            continue;
        }
        if (srv->hooks.revoke) {
            (void)srv->hooks.revoke(srv->hooks.ctx, grant->consumer,
                                    grant->endpoint, grant->rights);
        }
        grant->consumer = 0;
        grant->endpoint = 0;
        grant->rights = 0;
    }
}

static void handle_register(service_server_t *srv, service_msg_t *msg) {
    char interface_id[SERVICE_ID_MAX + 1];
    unsigned long epword = msg->words[0];
    int endpoint = (int)(epword & 0xffffUL);
    unsigned int rights = (unsigned int)((epword >> 16) & 0xffffUL);
    int version = 0;
    if (!word_to_int(msg->words[1], &version) ||
        endpoint <= 0 || version <= 0) {
        msg->code = -22;
        return;
    }
    msg_get_id(msg, 2, interface_id, sizeof(interface_id));

    if (!srv->hooks.endpoint_owner) {
        msg->code = -95;
        return;
    }
    int owner = srv->hooks.endpoint_owner(srv->hooks.ctx, endpoint);
    if (owner != msg->from) {
        msg->code = -1;
        return;
    }

    int old_endpoint = entry_endpoint(srv, interface_id);
    if (old_endpoint > 0) {
        int old_owner = srv->hooks.endpoint_owner(srv->hooks.ctx,
                                                   old_endpoint);
        revoke_grants_ex(srv, old_endpoint, old_owner != owner);
    }

    service_provider_t provider = {
        .interface_id = interface_id,
        .version = version,
        .binding = SERVICE_BINDING_IPC,
        .endpoint = endpoint,
        .rights = rights ? rights : SERVICE_RIGHTS_ALL,
    };
    msg->code = service_register(srv->svc, owner, &provider);
}

static void handle_unregister(service_server_t *srv, service_msg_t *msg) {
    char interface_id[SERVICE_ID_MAX + 1];
    msg_get_id(msg, 0, interface_id, sizeof(interface_id));
    int endpoint = entry_endpoint(srv, interface_id);
    msg->code = service_registry_unregister(&srv->svc->registry,
                                            interface_id, (int)msg->from);
    if (msg->code == 0 && endpoint > 0) {
        revoke_grants(srv, endpoint);
    }
}

static void handle_cap_request(service_server_t *srv, service_msg_t *msg) {
    char interface_id[SERVICE_ID_MAX + 1];
    int min_version = 0;
    unsigned int rights = 0;
    if (!word_to_int(msg->words[0], &min_version) ||
        !word_to_u32(msg->words[1], &rights)) {
        msg->code = -22;
        return;
    }
    msg_get_id(msg, 2, interface_id, sizeof(interface_id));

    service_cap_handle_t cap;
    msg->code = service_cap_request(&srv->svc->registry, interface_id,
                                    min_version, rights, &cap);
    if (msg->code < 0) {
        return;
    }

    if (srv->hooks.authorize &&
        srv->hooks.authorize(srv->hooks.ctx, (int)msg->from, interface_id,
                             cap.rights) < 0) {
        msg->code = -1;
        return;
    }

    if (cap.binding == SERVICE_BINDING_IPC) {
        if (!srv->hooks.grant) {
            msg->code = -95;
            return;
        }
        int token = srv->hooks.grant(srv->hooks.ctx, (int)msg->from,
                                     cap.endpoint, cap.rights);
        if (token <= 0) {
            msg->code = token < 0 ? token : -1;
            return;
        }
        if (record_grant(srv, (int)msg->from, cap.endpoint,
                         cap.rights) < 0) {
            if (srv->hooks.revoke) {
                (void)srv->hooks.revoke(srv->hooks.ctx, (int)msg->from,
                                        cap.endpoint, cap.rights);
            }
            msg->code = -12;
            return;
        }
        msg->words[5] = (unsigned long)token;
    }

    msg->words[0] = (unsigned long)cap.endpoint;
    msg->words[1] = (unsigned long)cap.version;
    msg->words[2] = (unsigned long)cap.rights;
    msg->words[3] = (unsigned long)cap.binding;
    msg->words[4] = (unsigned long)SERVICE_STATE_RUNNING;
}

static void handle_cap_revoke(service_server_t *srv, service_msg_t *msg) {
    char interface_id[SERVICE_ID_MAX + 1];
    msg_get_id(msg, 0, interface_id, sizeof(interface_id));
    int endpoint = entry_endpoint(srv, interface_id);
    msg->code = service_cap_revoke(&srv->svc->registry, interface_id,
                                   (int)msg->from);
    if (msg->code == 0 && endpoint > 0) {
        revoke_grants(srv, endpoint);
    }
}

static void handle_stop(service_server_t *srv, service_msg_t *msg) {
    char interface_id[SERVICE_ID_MAX + 1];
    msg_get_id(msg, 0, interface_id, sizeof(interface_id));
    service_info_t info;
    int rc = service_registry_lookup(&srv->svc->registry, interface_id, 0,
                                     &info);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    if (info.binding == SERVICE_BINDING_IPC && srv->hooks.kill) {
        rc = srv->hooks.kill(srv->hooks.ctx, info.owner);
        if (rc < 0) {
            msg->code = rc;
            return;
        }
    }
    int endpoint = entry_endpoint(srv, interface_id);
    msg->code = service_registry_unregister(&srv->svc->registry,
                                            interface_id, info.owner);
    if (msg->code == 0 && endpoint > 0) {
        revoke_grants(srv, endpoint);
    }
}

static void service_image_name(const char *interface_id, char *out,
                               int max) {
    int i = 0;
    while (interface_id[i] && interface_id[i] != '.' && i + 1 < max) {
        out[i] = interface_id[i];
        i++;
    }
    out[i] = 0;
}

static void handle_start(service_server_t *srv, service_msg_t *msg) {
    char interface_id[SERVICE_ID_MAX + 1];
    msg_get_id(msg, 0, interface_id, sizeof(interface_id));
    service_info_t info;
    if (service_registry_lookup(&srv->svc->registry, interface_id, 0,
                                &info) == 0) {
        msg->code = -16;
        return;
    }
    if (!srv->hooks.spawn) {
        msg->code = -95;
        return;
    }
    char image[SERVICE_ID_MAX + 1];
    service_image_name(interface_id, image, sizeof(image));
    int pid = srv->hooks.spawn(srv->hooks.ctx, image);
    if (pid > 0) {
        msg->words[0] = (unsigned long)pid;
        msg->code = 0;
    } else {
        msg->code = pid;
    }
}

static void handle_restart(service_server_t *srv, service_msg_t *msg) {
    handle_stop(srv, msg);
    if (msg->code < 0) {
        return;
    }
    handle_start(srv, msg);
}

static void handle_list(service_server_t *srv, service_msg_t *msg) {
    int index = 0;
    if (!word_to_int(msg->words[0], &index)) {
        msg->code = -22;
        return;
    }
    service_info_t info;
    msg->code = service_registry_list(&srv->svc->registry, index, &info);
    if (msg->code < 0) {
        return;
    }
    msg->words[0] = (unsigned long)((unsigned int)info.endpoint |
                                    ((unsigned int)info.owner << 16));
    msg->words[1] = (unsigned long)((unsigned int)info.version |
                                    ((unsigned int)info.binding << 16) |
                                    ((unsigned int)info.state << 24));
    msg->words[2] = (unsigned long)info.rights;
    msg_put_id(msg, 3, info.interface_id);
}

void service_server_init(service_server_t *srv, service_t *svc,
                         const service_server_hooks_t *hooks) {
    if (!srv) {
        return;
    }
    srv->svc = svc;
    for (int i = 0; i < SERVICE_GRANTS_MAX; i++) {
        srv->grants[i].consumer = 0;
        srv->grants[i].endpoint = 0;
        srv->grants[i].rights = 0;
    }
    if (hooks) {
        srv->hooks = *hooks;
    } else {
        srv->hooks.endpoint_owner = 0;
        srv->hooks.grant = 0;
        srv->hooks.revoke = 0;
        srv->hooks.authorize = 0;
        srv->hooks.alive = 0;
        srv->hooks.kill = 0;
        srv->hooks.spawn = 0;
        srv->hooks.ctx = 0;
    }
}

int service_server_dispatch(service_server_t *srv, service_msg_t *msg) {
    if (!srv || !srv->svc || !msg) {
        return -22;
    }
    msg->code = 0;
    reap_dead(srv);
    reap_grants(srv);
    switch (msg->label) {
    case SERVICE_OP_REGISTER:
        handle_register(srv, msg);
        break;
    case SERVICE_OP_UNREGISTER:
        handle_unregister(srv, msg);
        break;
    case SERVICE_OP_CAP_REQUEST:
        handle_cap_request(srv, msg);
        break;
    case SERVICE_OP_CAP_REVOKE:
        handle_cap_revoke(srv, msg);
        break;
    case SERVICE_OP_STOP:
        handle_stop(srv, msg);
        break;
    case SERVICE_OP_START:
        handle_start(srv, msg);
        break;
    case SERVICE_OP_RESTART:
        handle_restart(srv, msg);
        break;
    case SERVICE_OP_LIST:
        handle_list(srv, msg);
        break;
    default:
        msg->code = -22;
        break;
    }
    return (int)msg->code;
}
