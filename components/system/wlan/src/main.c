/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * EL0 WLAN service.  Links the SC8280XP WCN6855 driver directly, owns the
 * WLAN control endpoint and drives wlan_poll() in short sleep slices.
 *
 * The same process also serves net.v1 on that endpoint, so lwIP/dev and
 * other network clients can exchange raw Ethernet frames over the connected
 * Wi-Fi link without a second process owning the controller.
 */

#include "wlan.h"
#include "wlan_ipc.h"
#include "net_ipc.h"
#include "net_ipc_wire.generated.h"
#include "json.h"
#include "libuser.h"
#include "runtime.h"
#include "service_client.h"
#include "oa_app_config.generated.h"

#include <stddef.h>
#include <string.h>

#define WLAN_CONFIG_PATH "/fat/etc/wlan.json"
#define WLAN_CONFIG_MAX 4096u

static int g_config_loaded;

static void service_log(const char *text) {
    if (text) {
        (void)rt_console_write_async(text, oa_strlen(text));
    }
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int parse_mac(const char *text, unsigned char mac[WLAN_MAC_LEN]) {
    unsigned long len = strlen(text);
    if (len != 17) {
        return -1;
    }
    for (int i = 0; i < 6; i++) {
        int hi = hex_nibble(text[i * 3]);
        int lo = hex_nibble(text[i * 3 + 1]);
        if (hi < 0 || lo < 0) {
            return -1;
        }
        if (i < 5 && text[i * 3 + 2] != ':') {
            return -1;
        }
        mac[i] = (unsigned char)((hi << 4) | lo);
    }
    return 0;
}

static int json_member(const oa_json_doc_t *doc, const char *key) {
    int index = oa_json_object_get(doc, doc->root, key);
    if (index == OA_JSON_ENOTFOUND) {
        return -1;
    }
    return index;
}

static int parse_wlan_config(const char *text, unsigned long len,
                             wlan_config_t *config) {
    oa_json_doc_t doc;
    oa_json_node_t nodes[64];
    if (!config || oa_json_parse(&doc, nodes, 64, text, len) != OA_JSON_OK ||
        !doc.count || nodes[doc.root].type != OA_JSON_OBJECT) {
        return -1;
    }
    memset(config, 0, sizeof(*config));
    config->width = 160;
    config->he_allowed = 1;

    int index;
    unsigned long out_len = 0;
    if ((index = json_member(&doc, "ssid")) >= 0) {
        if (oa_json_get_string(&doc, index, config->ssid,
                               sizeof(config->ssid), &out_len) != OA_JSON_OK ||
            out_len > WLAN_SSID_MAX) {
            return -1;
        }
    } else if (index != -1) {
        return -1;
    }
    if ((index = json_member(&doc, "psk")) >= 0) {
        if (oa_json_get_string(&doc, index, config->psk,
                               sizeof(config->psk), &out_len) != OA_JSON_OK ||
            out_len > WLAN_PASSWORD_MAX) {
            return -1;
        }
    } else if (index != -1) {
        return -1;
    }
    if ((index = json_member(&doc, "country")) >= 0) {
        char country[8];
        if (oa_json_get_string(&doc, index, country, sizeof(country),
                               &out_len) != OA_JSON_OK || out_len > 2) {
            return -1;
        }
        memcpy(config->country, country, out_len);
        config->country[out_len] = 0;
    } else if (index != -1) {
        return -1;
    }
    if ((index = json_member(&doc, "width")) >= 0) {
        long long width = 0;
        if (oa_json_get_int(&doc, index, &width) != OA_JSON_OK ||
            (width != 20 && width != 40 && width != 80 && width != 160)) {
            return -1;
        }
        config->width = (unsigned int)width;
    } else if (index != -1) {
        return -1;
    }
    if ((index = json_member(&doc, "phy")) >= 0) {
        char phy[8];
        if (oa_json_get_string(&doc, index, phy, sizeof(phy), &out_len) !=
            OA_JSON_OK) {
            return -1;
        }
        if (strcmp(phy, "he") == 0) {
            config->he_allowed = 1;
        } else if (strcmp(phy, "vht") == 0) {
            config->he_allowed = 0;
        } else {
            return -1;
        }
    } else if (index != -1) {
        return -1;
    }
    if ((index = json_member(&doc, "board")) >= 0) {
        if (oa_json_get_string(&doc, index, config->board,
                               sizeof(config->board), &out_len) != OA_JSON_OK ||
            out_len > WLAN_BOARD_MAX) {
            return -1;
        }
    } else if (index != -1) {
        return -1;
    }
    if ((index = json_member(&doc, "mac")) >= 0) {
        char mac[24];
        if (oa_json_get_string(&doc, index, mac, sizeof(mac), &out_len) !=
            OA_JSON_OK || parse_mac(mac, config->mac) != 0) {
            return -1;
        }
        config->mac_valid = 1;
    } else if (index != -1) {
        return -1;
    }
    return 0;
}

static void load_wlan_config(void) {
    oa_stat_t st;
    if (oa_stat("/fat/etc", &st) != 0) {
        return; /* VFS not mounted yet; retry from the main loop */
    }
    g_config_loaded = 1;
    if (oa_stat(WLAN_CONFIG_PATH, &st) != 0 || st.size == 0 ||
        st.size >= WLAN_CONFIG_MAX) {
        service_log("[wlan] /fat/etc/wlan.json missing or too large; scan-only\n");
        return;
    }
    static char text[WLAN_CONFIG_MAX];
    unsigned long size = st.size;
    long fd = oa_open(WLAN_CONFIG_PATH, OA_O_RDONLY, 0);
    if (fd < 0) {
        service_log("[wlan] open /fat/etc/wlan.json failed\n");
        return;
    }
    unsigned long done = 0;
    while (done < size) {
        long n = oa_read((int)fd, text + done, size - done);
        if (n <= 0) {
            break;
        }
        done += (unsigned long)n;
    }
    (void)oa_close((int)fd);
    if (done != size) {
        service_log("[wlan] read /fat/etc/wlan.json failed\n");
        return;
    }
    text[done] = 0;

    wlan_config_t config;
    if (parse_wlan_config(text, done, &config) != 0) {
        service_log("[wlan] invalid /fat/etc/wlan.json\n");
        return;
    }
    int rc = wlan_set_config(&config);
    memset(config.psk, 0, sizeof(config.psk));
    if (rc != 0) {
        service_log("[wlan] /fat/etc/wlan.json rejected by driver\n");
        return;
    }
    service_log("[wlan] config loaded /fat/etc/wlan.json\n");
}

/* ---- WLAN control IPC -------------------------------------------------- */

static void handle_wlan_request(oa_ipc_msg_t *msg) {
    msg->code = 0;
    switch (msg->label) {
    case WLAN_IPC_OP_STATUS: {
        wlan_status_t st;
        if (wlan_get_status(&st) != 0) {
            msg->code = WLAN_IPC_INVALID;
            return;
        }
        msg->words[0] = (unsigned long)st.scanning;
        msg->words[1] = (unsigned long)st.connected;
        msg->words[2] = (unsigned long)st.scan_count;
        msg->words[3] = (unsigned long)st.enabled;
        msg->words[4] = (unsigned long)st.auto_scan;
        msg->words[5] = (unsigned long)st.scan_seq;
        msg->words[6] = (unsigned long)(long)st.selected_ap;
        msg->words[7] = (unsigned long)st.have_ip;
        return;
    }
    case WLAN_IPC_OP_SCAN:
        msg->code = wlan_scan_request();
        return;
    case WLAN_IPC_OP_DISCONNECT:
        msg->code = wlan_disconnect();
        return;
    case WLAN_IPC_OP_AP: {
        int index = (int)msg->words[0];
        wlan_ap_t ap;
        if (wlan_get_scan_result(index, &ap) != 0) {
            msg->code = WLAN_IPC_INVALID;
            return;
        }
        size_t len = 0;
        while (len < WLAN_SSID_MAX && ap.ssid[len]) {
            len++;
        }
        msg->words[1] = (unsigned long)(long)ap.rssi;
        msg->words[2] = (unsigned long)len;
        unsigned char *dst = (unsigned char *)&msg->words[3];
        for (size_t i = 0; i < len; i++) {
            dst[i] = (unsigned char)ap.ssid[i];
        }
        if (len < 40) {
            dst[len] = 0;
        }
        return;
    }
    default:
        msg->code = WLAN_IPC_INVALID;
        return;
    }
}

/* ---- net.v1 IPC server ------------------------------------------------- */

#define NET_SESSIONS 8

typedef struct {
    int used;
    long pid;
    long shm_id;
    unsigned int shm_token;
    unsigned char *page;
    unsigned int va;
} net_session_t;

static net_session_t g_sessions[NET_SESSIONS];

static net_session_t *session_find(long pid) {
    for (int i = 0; i < NET_SESSIONS; i++) {
        if (g_sessions[i].used && g_sessions[i].pid == pid) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static net_session_t *session_alloc(long pid) {
    net_session_t *existing = session_find(pid);
    if (existing) {
        return existing;
    }
    for (int i = 0; i < NET_SESSIONS; i++) {
        if (!g_sessions[i].used) {
            return &g_sessions[i];
        }
    }
    return 0;
}

static void op_open(oa_ipc_msg_t *msg) {
    char name[NET_IPC_NAME_MAX];
    if (net_ipc_decode_open_name(msg, name, sizeof(name)) < 0) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    int dev = wlan_net_open(name);
    if (dev < 0) {
        msg->code = dev;
        return;
    }
    msg->words[0] = (unsigned long)dev;
    msg->code = 0;
}

static void op_close(oa_ipc_msg_t *msg) {
    int rc = wlan_net_close((int)msg->words[0]);
    msg->code = rc < 0 ? rc : 0;
}

static void op_attach(oa_ipc_msg_t *msg) {
    if (msg->words[0] != NET_IPC_MAGIC ||
        msg->words[1] != NET_IPC_VERSION || msg->cap == 0) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    unsigned int kind = 0;
    unsigned int object = 0;
    unsigned int rights = 0;
    if (rt_cap_inspect(msg->cap, &kind, &object, &rights) != 0 ||
        kind != OA_CAP_OBJ_SHM) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    net_session_t *session = session_alloc(msg->from);
    if (!session) {
        msg->code = NET_IPC_NO_MEMORY;
        return;
    }
    int slot = (int)(session - g_sessions);
    if (session->shm_id > 0 && session->va != 0) {
        (void)rt_shm_unmap(session->shm_id, session->va);
    }
    memset(session, 0, sizeof(*session));
    unsigned int va = NET_IPC_SHM_VA +
                      (unsigned int)slot * NET_IPC_SHM_SIZE;
    if (rt_shm_map(object, va, OA_SHM_READ | OA_SHM_WRITE) != 0) {
        msg->code = NET_IPC_NO_MEMORY;
        return;
    }
    session->used = 1;
    session->pid = msg->from;
    session->shm_id = (long)object;
    session->shm_token = msg->cap;
    session->page = (unsigned char *)(unsigned long)va;
    session->va = va;
    msg->code = 0;
}

static void op_mac(oa_ipc_msg_t *msg) {
    unsigned char mac[6] = {0, 0, 0, 0, 0, 0};
    int rc = wlan_net_mac((int)msg->words[0], mac);
    if (rc != 0) {
        msg->code = rc;
        return;
    }
    unsigned long packed = 0;
    for (int i = 0; i < 6; i++) {
        packed |= (unsigned long)mac[i] << (8 * i);
    }
    msg->words[0] = packed;
    msg->code = 0;
}

static void op_link(oa_ipc_msg_t *msg) {
    unsigned int speed = 0;
    unsigned int duplex = 0;
    int rc = wlan_net_link((int)msg->words[0], &speed, &duplex);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->words[1] = speed;
    msg->words[2] = duplex;
    msg->code = 0;
}

static void op_info(oa_ipc_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned int count = (unsigned int)msg->words[1];
    if (count > NET_IPC_INFO_MAX) {
        count = NET_IPC_INFO_MAX;
    }
    int rc = wlan_net_info((int)msg->words[0],
                      (unsigned int *)session->page, count);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void op_stats(oa_ipc_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned int count = (unsigned int)msg->words[1];
    if (count > NET_IPC_STATS_MAX) {
        count = NET_IPC_STATS_MAX;
    }
    int rc = wlan_net_stats((int)msg->words[0],
                       (unsigned int *)session->page, count);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void op_read(oa_ipc_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned long len = msg->words[1];
    if (len == 0 || len > NET_IPC_SHM_SIZE) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    int rc = wlan_net_read((int)msg->words[0], session->page,
                      (unsigned int)len);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void op_write(oa_ipc_msg_t *msg) {
    net_session_t *session = session_find(msg->from);
    if (!session || !session->page) {
        msg->code = NET_IPC_NO_CLIENT;
        return;
    }
    unsigned long len = msg->words[1];
    if (len == 0 || len > NET_IPC_SHM_SIZE) {
        msg->code = NET_IPC_INVALID;
        return;
    }
    int rc = wlan_net_write((int)msg->words[0], session->page,
                       (unsigned int)len);
    if (rc < 0) {
        msg->code = rc;
        return;
    }
    msg->words[0] = (unsigned long)rc;
    msg->code = 0;
}

static void handle_net_request(oa_ipc_msg_t *msg) {
    msg->code = 0;
    switch (msg->label) {
    case NET_IPC_OP_OPEN:
        op_open(msg);
        break;
    case NET_IPC_OP_CLOSE:
        op_close(msg);
        break;
    case NET_IPC_OP_ATTACH:
        op_attach(msg);
        break;
    case NET_IPC_OP_MAC:
        op_mac(msg);
        break;
    case NET_IPC_OP_LINK:
        op_link(msg);
        break;
    case NET_IPC_OP_INFO:
        op_info(msg);
        break;
    case NET_IPC_OP_STATS:
        op_stats(msg);
        break;
    case NET_IPC_OP_READ:
        op_read(msg);
        break;
    case NET_IPC_OP_WRITE:
        op_write(msg);
        break;
    default:
        msg->code = NET_IPC_INVALID;
        break;
    }
}

int main(void) {
    if (wlan_init() != 0) {
        service_log("[wlan] init failed\n");
        for (;;) {
            rt_sleep_ticks(1000);
        }
    }
    int ep = OA_APP_ENDPOINT;
    if (ep <= 0) {
        ep = OA_EP_NET;
    }
    (void)oa_service_register(WLAN_IPC_SERVICE_NAME, 1, ep);
    (void)oa_service_register("net", 1, ep);
    {
        char line[96];
        int n = oa_snprintf(line, sizeof(line),
                            "[wlan] service online ep=%d net.v1\n", ep);
        if (n > 0) {
            (void)rt_console_write_async(line, (unsigned long)n);
        }
    }
    for (;;) {
        if (!g_config_loaded) {
            load_wlan_config();
        }
        oa_ipc_msg_t msg;
        while (rt_ipc_try_recv(ep, &msg) == 0) {
            if (msg.label >= NET_IPC_OP_OPEN &&
                msg.label <= NET_IPC_OP_WRITE) {
                handle_net_request(&msg);
            } else {
                handle_wlan_request(&msg);
            }
            msg.label = OA_IPC_OP_REPLY;
            rt_ipc_reply(&msg);
        }
        wlan_poll();
        rt_sleep_ticks(2);
    }
    return 0;
}
