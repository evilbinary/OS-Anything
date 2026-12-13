/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 * Date: 2026-12-13
 */

#include "service_registry.h"

static int id_too_long(const char *s) {
    int n = 0;
    while (s[n]) {
        if (n >= SERVICE_ID_MAX) {
            return 1;
        }
        n++;
    }
    return 0;
}

static int id_eq(const char *a, const char *b) {
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void id_copy(char *dst, const char *src) {
    int i = 0;
    while (src[i] && i < SERVICE_ID_MAX) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static service_entry_t *find_entry(service_registry_t *sm,
                                   const char *interface_id) {
    if (!sm || !interface_id || !interface_id[0]) {
        return 0;
    }
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        if (sm->entries[i].used &&
            id_eq(sm->entries[i].interface_id, interface_id)) {
            return &sm->entries[i];
        }
    }
    return 0;
}

static void entry_clear(service_entry_t *entry) {
    entry->used = 0;
    entry->interface_id[0] = 0;
    entry->version = 0;
    entry->binding = 0;
    entry->endpoint = 0;
    entry->ops = 0;
    entry->ctx = 0;
    entry->owner = 0;
    entry->rights = 0;
    entry->state = 0;
}

static void entry_fill(service_info_t *out, const service_entry_t *entry) {
    id_copy(out->interface_id, entry->interface_id);
    out->version = entry->version;
    out->binding = entry->binding;
    out->endpoint = entry->endpoint;
    out->ops = entry->ops;
    out->ctx = entry->ctx;
    out->owner = entry->owner;
    out->rights = entry->rights;
    out->state = entry->state;
}

void service_registry_init(service_registry_t *sm) {
    if (!sm) {
        return;
    }
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        entry_clear(&sm->entries[i]);
    }
}

int service_registry_register(service_registry_t *sm, int owner,
                              const service_provider_t *provider) {
    if (!sm || !provider || !provider->interface_id ||
        !provider->interface_id[0] || provider->version <= 0 ||
        id_too_long(provider->interface_id)) {
        return -22;
    }

    const void *ops = 0;
    void *ctx = 0;
    int endpoint = 0;
    if (provider->binding == SERVICE_BINDING_IPC) {
        if (provider->endpoint <= 0 || owner <= 0) {
            return -22;
        }
        endpoint = provider->endpoint;
    } else if (provider->binding == SERVICE_BINDING_DIRECT) {
        if (!provider->ops) {
            return -22;
        }
        ops = provider->ops;
        ctx = provider->ctx;
    } else {
        return -22;
    }

    service_entry_t *entry = find_entry(sm, provider->interface_id);
    if (entry) {
        if (entry->owner != owner) {
            return -1;
        }
    } else {
        for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
            if (!sm->entries[i].used) {
                entry = &sm->entries[i];
                entry_clear(entry);
                entry->used = 1;
                id_copy(entry->interface_id, provider->interface_id);
                break;
            }
        }
    }
    if (!entry) {
        return -12;
    }

    entry->version = provider->version;
    entry->binding = provider->binding;
    entry->endpoint = endpoint;
    entry->ops = ops;
    entry->ctx = ctx;
    entry->owner = owner;
    entry->rights = provider->rights ? provider->rights
                                     : SERVICE_RIGHTS_ALL;
    entry->state = SERVICE_STATE_RUNNING;
    return 0;
}

int service_registry_unregister(service_registry_t *sm,
                                const char *interface_id, int owner) {
    service_entry_t *entry = find_entry(sm, interface_id);
    if (!entry) {
        return -2;
    }
    if (entry->owner != owner) {
        return -1;
    }
    entry_clear(entry);
    return 0;
}

int service_registry_lookup(const service_registry_t *sm,
                            const char *interface_id, int min_version,
                            service_info_t *out) {
    if (!sm || !interface_id || !interface_id[0] ||
        min_version < 0 || !out) {
        return -22;
    }
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        const service_entry_t *entry = &sm->entries[i];
        if (!entry->used || !id_eq(entry->interface_id, interface_id)) {
            continue;
        }
        if (entry->state != SERVICE_STATE_RUNNING) {
            return -2;
        }
        if (entry->version < min_version) {
            return -95;
        }
        entry_fill(out, entry);
        return 0;
    }
    return -2;
}

int service_registry_list(const service_registry_t *sm, int index,
                          service_info_t *out) {
    if (!sm || index < 0 || !out) {
        return -22;
    }
    int seen = 0;
    for (int i = 0; i < SERVICE_REGISTRY_MAX; i++) {
        const service_entry_t *entry = &sm->entries[i];
        if (!entry->used) {
            continue;
        }
        if (seen == index) {
            entry_fill(out, entry);
            return 0;
        }
        seen++;
    }
    return -2;
}

int service_registry_set_state(service_registry_t *sm,
                               const char *interface_id, int state) {
    if (state < SERVICE_STATE_STARTING || state > SERVICE_STATE_FAILED) {
        return -22;
    }
    service_entry_t *entry = find_entry(sm, interface_id);
    if (!entry) {
        return -2;
    }
    entry->state = state;
    return 0;
}
