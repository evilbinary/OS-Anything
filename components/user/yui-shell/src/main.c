/*
 * OS-Anything
 * Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
 * SPDX-License-Identifier: Apache-2.0
 *
 * YUI Shell desktop app.  Runs as a fullscreen borderless xclient window
 * (wallpaper, menubar, dock, quick panel).  Dock clicks fork/exec the
 * generic /bin/yui-app host; each app creates its own xclient window so
 * xserver composites real multi-process windows.
 */

#include "libuser.h"
#include "yui_port.h"
#include "xclient.h"
#include "mk.h"
#include "service.h"
#include "oa_auth_types.h"
#include "oa_auth_wire.h"

#include "backend.h"
#include "focus.h"
#include "js_module.h"
#include "layer.h"
#include "layer_update.h"
#include "layout.h"

#include <stdlib.h>
#include <string.h>

#define UI_W 1280
#define UI_H 720
#define YUI_OUT_DIR "/ext2/uhome"

typedef struct {
    const char *dock_id;
    const char *json_path;
    const char *title;
    const char *test_name;
} shell_app_t;

static const shell_app_t g_shell_apps[] = {
    {"dock_files", "/apps/yui-shell/apps/files/app.json", "Files", "files"},
    {"dock_terminal", "/apps/yui-shell/apps/terminal/app.json", "Terminal", "terminal"},
    {"dock_editor", "/apps/yui-shell/apps/editor/app.json", "Editor", "editor"},
    {"dock_browser", "/apps/yui-shell/apps/browser/app.json", "Browser", "browser"},
    {"dock_music", "/apps/yui-shell/apps/music/app.json", "Music", "music"},
    {"dock_gallery", "/apps/yui-shell/apps/gallery/app.json", "Gallery", "gallery"},
    {"dock_store", "/apps/yui-shell/apps/store/app.json", "Store", "store"},
    {"dock_tasks", "/apps/yui-shell/apps/tasks/app.json", "Task Manager", "tasks"},
    {"dock_settings", "/apps/yui-shell/apps/settings/app.json", "Settings", "settings"},
};

static int g_test_mode;
static int g_launch_slot;
static int g_preview_slot;
static long g_last_pid = -1;
static const char *g_override_test_name;

#define YUI_LOCK_MAX_USERS 8

typedef struct {
    uint32_t uid;
    uint32_t role;
    unsigned int color;
    unsigned int avatar_id;
    char name[32];
    char display[24];
} yui_lock_user_t;

static uint32_t g_login_sid;
static uint32_t g_login_uid;
static int g_login_ready;
static int g_identity_ready;
static int g_locked;
static int g_lock_user_count;
static int g_lock_selected;
static yui_lock_user_t g_lock_users[YUI_LOCK_MAX_USERS];

static void log_write_all(const char *text, unsigned long len) {
    while (len > 0) {
        long n = oa_write(1, text, len);
        if (n > 0) {
            text += n;
            len -= (unsigned long)n;
        } else {
            oa_sleep_ms(1);
        }
    }
}

static void log_line(const char *text) {
    if (!text) {
        return;
    }
    log_write_all(text, (unsigned long)strlen(text));
}

static void log_value(const char *prefix, long value) {
    char buf[192];
    int n = oa_snprintf(buf, sizeof(buf), "%s%ld\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static void log_hex(const char *prefix, unsigned int value) {
    char buf[128];
    int n = oa_snprintf(buf, sizeof(buf), "%s%x\n", prefix, value);
    if (n > 0) {
        log_write_all(buf, (unsigned long)n);
    }
}

static int file_available(const char *path) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd >= 0) {
        oa_close(fd);
        return 1;
    }
    return 0;
}

static int marker_file_exists(const char *path) {
    int fd = (int)oa_open(path, OA_O_RDONLY, 0);
    if (fd >= 0) {
        oa_close(fd);
        return 1;
    }
    return 0;
}

static void marker_file_create(const char *path) {
    int fd = (int)oa_open(path, OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd >= 0) {
        (void)oa_write(fd, "ok\n", 3);
        oa_close(fd);
    }
}

static int wait_for_marker(const char *path, int timeout_ms) {
    for (int waited = 0; waited < timeout_ms; waited += 20) {
        if (marker_file_exists(path)) {
            return 1;
        }
        oa_sleep_ms(20);
    }
    return 0;
}

static void wait_for_assets(void) {
    for (int i = 0; i < 500; i++) {
        if (file_available("/apps/yui-shell/ui.json") &&
            file_available("/apps/yui-shell/shell.js") &&
            file_available("/apps/yui-shell/registry.js") &&
            file_available("/bin/yui-app")) {
            return;
        }
        oa_sleep_ms(20);
    }
}

static void tap_layer(const char *id) {
    int x = 0, y = 0, w = 0, h = 0;
    oa_yui_layer_rect(id, &x, &y, &w, &h);
    oa_yui_tap(x + w / 2, y + h / 2);
}

static int ui_text_equals(const char *id, const char *expect) {
    Layer *l = oa_yui_find_layer(id);
    return l && l->text && strcmp(l->text, expect) == 0;
}

static int save_shot(const char *name) {
    char path[128];
    char prefix[128];
    oa_snprintf(path, sizeof(path), YUI_OUT_DIR "/yui-shell-%s.png", name);
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    int rc = oa_yui_screenshot_png(path);
    oa_snprintf(prefix, sizeof(prefix), "[yui-shell] shot %s rc=", name);
    log_value(prefix, rc);
    return rc;
}

static long spawn_app_process(const char *json_path, const char *title,
                              const char *test_name) {
    int x;
    int y;
    if (test_name && strcmp(test_name, "preview") == 0) {
        int slot = g_preview_slot++ % 2;
        x = slot ? 48 : 24;
        y = slot ? 132 : 30;
    } else {
        int slot = g_launch_slot++ % 3;
        x = 40 + slot * 18;
        y = 54 + slot * 18;
    }
    char xbuf[16];
    char ybuf[16];
    oa_snprintf(xbuf, sizeof(xbuf), "%d", x);
    oa_snprintf(ybuf, sizeof(ybuf), "%d", y);
    long pid = oa_fork();
    if (pid < 0) {
        log_value("[yui-shell] fork failed=", pid);
        return pid;
    }
    if (pid == 0) {
        char *argv[7];
        argv[0] = "yui-app";
        argv[1] = (char *)json_path;
        argv[2] = (char *)title;
        argv[3] = xbuf;
        argv[4] = ybuf;
        argv[5] = (char *)(test_name ? test_name : "");
        argv[6] = 0;
        char *envp[1] = {0};
        long rc = oa_execve("/bin/yui-app", argv, envp);
        char line[96];
        int n = oa_snprintf(line, sizeof(line),
                            "[yui-shell] execve failed=%ld\n", rc);
        if (n > 0) {
            oa_write(1, line, (unsigned long)n);
        }
        oa_exit(127);
    }
    log_value("[yui-shell] launch ", pid);
    return pid;
}

static int wait_child_ok(long pid) {
    if (pid <= 0) {
        return 0;
    }
    int status = -1;
    long rc = oa_waitpid((int)pid, &status, 0);
    return rc == pid && (((status >> 8) & 0xff) == 0);
}

static const shell_app_t *app_for_dock(const char *id) {
    if (!id) {
        return 0;
    }
    for (unsigned long i = 0;
         i < sizeof(g_shell_apps) / sizeof(g_shell_apps[0]); i++) {
        if (strcmp(g_shell_apps[i].dock_id, id) == 0) {
            return &g_shell_apps[i];
        }
    }
    return 0;
}

static void shell_dock_click(const char *id, void *user) {
    (void)user;
    const shell_app_t *app = app_for_dock(id);
    if (!app) {
        return;
    }
    const char *mode = g_override_test_name
                           ? g_override_test_name
                           : (g_test_mode ? app->test_name : "");
    g_last_pid = spawn_app_process(app->json_path, app->title, mode);
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        (void)js_module_call_event("shellDockClick", layer);
    }
}

static void save_theme_config(const char *mode) {
    if (!mode || !mode[0]) {
        return;
    }
    char buf[64];
    int n = oa_snprintf(buf, sizeof(buf), "{\"themeMode\":\"%s\"}\n",
                        mode);
    if (n <= 0) {
        return;
    }
    int fd = (int)oa_open("/apps/yui-shell/config.json",
                          OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
    if (fd < 0) {
        char cfg_path[96];
        if (oa_user_home_path(cfg_path, sizeof(cfg_path),
                              "yui-shell-config.json") == 0) {
            fd = (int)oa_open(cfg_path,
                              OA_O_WRONLY | OA_O_CREAT | OA_O_TRUNC, 0644);
        }
    }
    if (fd >= 0) {
        (void)oa_write(fd, buf, (unsigned long)n);
        oa_close(fd);
    }
}

static void shell_theme_click(const char *id, void *user) {
    (void)user;
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        (void)js_module_call_event("shellThemeClick", layer);
    }
    const char *mode = oa_yui_theme_name();
    if (mode && mode[0]) {
        save_theme_config(mode);
    }
}

static int login_init(void) {
    service_cap_handle_t handle;
    memset(&handle, 0, sizeof(handle));
    if (oa_service_cap_request("login", 1, OA_AUTH_RIGHT_BASIC,
                               &handle) != 0 ||
        handle.cap == 0) {
        return 0;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_LGW_OP_STATUS;
    long rc = mk_ipc_call(MK_EP_LOGIN, &msg);
    if (rc < 0 || msg.code != 0 ||
        msg.words[0] != OA_LGW_STATE_ACTIVE ||
        msg.words[1] == 0 ||
        msg.words[1] != (unsigned long)oa_getuid()) {
        return 0;
    }
    g_login_sid = (uint32_t)msg.words[3];
    g_login_uid = (uint32_t)msg.words[1];
    g_login_ready = 1;
    return 1;
}

static int login_request(unsigned long op, const char *pin) {
    if (!g_login_ready) {
        return -1;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = op;
    msg.words[0] = g_login_sid;
    if (pin) {
        oa_wire_put_text(msg.words, 1, 2, pin);
    }
    long rc = mk_ipc_call(MK_EP_LOGIN, &msg);
    if (rc < 0) {
        return (int)rc;
    }
    return (int)msg.code;
}

static int login_switch_request(const char *name, const char *pin) {
    if (!g_login_ready || !name || !pin) {
        return -1;
    }
    mk_msg_t msg;
    memset(&msg, 0, sizeof(msg));
    msg.label = OA_LGW_OP_SWITCH;
    oa_wire_put_text(msg.words, 0, 4, name);
    oa_wire_put_text(msg.words, 4, 2, pin);
    long rc = mk_ipc_call(MK_EP_LOGIN, &msg);
    if (rc < 0) {
        return (int)rc;
    }
    return (int)msg.code;
}

static void identity_cap_init(void) {
    if (g_identity_ready) {
        return;
    }
    service_cap_handle_t handle;
    memset(&handle, 0, sizeof(handle));
    if (oa_service_cap_request("identity", 1, OA_AUTH_RIGHT_BASIC,
                               &handle) == 0 &&
        handle.cap != 0) {
        g_identity_ready = 1;
    }
}

static void load_lock_users(void) {
    identity_cap_init();
    g_lock_user_count = 0;
    g_lock_selected = 0;
    if (!g_identity_ready) {
        return;
    }
    int found_current = 0;
    for (int i = 0; i < YUI_LOCK_MAX_USERS; i++) {
        mk_msg_t msg;
        memset(&msg, 0, sizeof(msg));
        msg.label = OA_IDW_OP_USER_LIST;
        msg.words[0] = (unsigned long)i;
        long rc = mk_ipc_call(MK_EP_IDENTITY, &msg);
        if (rc < 0 || msg.code != 0) {
            break;
        }
        yui_lock_user_t *u = &g_lock_users[g_lock_user_count];
        memset(u, 0, sizeof(*u));
        u->uid = (uint32_t)msg.words[0];
        u->role = (uint32_t)(msg.words[1] & 0xffUL);
        u->color = (unsigned int)((msg.words[1] >> 8) & 0xffffffUL);
        u->avatar_id = (unsigned int)((msg.words[1] >> 32) & 0xffUL);
        if (u->color == 0) {
            static const unsigned int fallback[] = {
                0x89b4faU, 0xa6e3a1U, 0xf9e2afU,
                0xf38ba8U, 0xcba6f7U, 0x94e2d5U,
            };
            u->color = fallback[g_lock_user_count % 6];
        }
        oa_wire_get_text(msg.words, 3, 4, u->name, sizeof(u->name));
        oa_wire_get_text(msg.words, 7, 3, u->display, sizeof(u->display));
        if (!found_current && u->uid == g_login_uid) {
            g_lock_selected = g_lock_user_count;
            found_current = 1;
        }
        g_lock_user_count++;
        int count = (int)msg.words[2];
        if (count > 0 && g_lock_user_count >= count) {
            break;
        }
    }
    if (!found_current) {
        g_lock_selected = 0;
    }
}

static Color lock_color(unsigned int rgb, unsigned char alpha) {
    Color c;
    c.r = (unsigned char)((rgb >> 16) & 0xffU);
    c.g = (unsigned char)((rgb >> 8) & 0xffU);
    c.b = (unsigned char)(rgb & 0xffU);
    c.a = alpha;
    return c;
}

static const char *lock_role_text(uint32_t role) {
    if (role == OA_ROLE_ADMIN) {
        return "Administrator";
    }
    if (role == OA_ROLE_GUEST) {
        return "Guest";
    }
    return "Standard user";
}

static void lock_set_visible(const char *id, int visible) {
    Layer *layer = oa_yui_find_layer(id);
    if (layer) {
        yui_set_visible(layer, visible);
    }
}

static void lock_set_hint(const char *text, int error) {
    Layer *hint = oa_yui_find_layer("lock_hint");
    if (!hint) {
        return;
    }
    const char *theme = oa_yui_theme_name();
    int light = theme && strcmp(theme, "light") == 0;
    unsigned int rgb;
    if (error) {
        rgb = light ? 0xD70015U : 0xFF453AU;
    } else {
        rgb = light ? 0x6E6E73U : 0xA1A1AAU;
    }
    yui_set_text(hint, text ? text : "");
    hint->color = lock_color(rgb, 0xff);
    mark_layer_dirty(hint, DIRTY_TEXT | DIRTY_COLOR);
}

static void lock_place_layer(const char *id, int x, int y, int w, int h) {
    Layer *layer = oa_yui_find_layer(id);
    if (!layer) {
        return;
    }
    layer->rect.x = x;
    layer->rect.y = y;
    layer->rect.w = w;
    layer->rect.h = h;
    layer->layout_base_rect = layer->rect;
    layer->layout_base_valid = 1;
    mark_layer_dirty(layer, DIRTY_RECT | DIRTY_LAYOUT | DIRTY_COLOR);
}

static void layout_lock_users(void) {
    int rows = (g_lock_user_count + 3) / 4;
    if (rows < 1) {
        rows = 1;
    }
    if (rows > 2) {
        rows = 2;
    }
    int list_h = rows * 52 + (rows - 1) * 10;
    int users_y = 692 - list_h;
    int label_y = users_y - 26;
    lock_place_layer("lock_accounts_label", 48, label_y, 240, 18);
    lock_place_layer("lock_users", 48, users_y, 772, list_h);
    for (int i = 0; i < YUI_LOCK_MAX_USERS; i++) {
        char tile_id[32];
        oa_snprintf(tile_id, sizeof(tile_id), "lock_user_tile_%d", i);
        int row = i / 4;
        int col = i % 4;
        lock_place_layer(tile_id, col * 196, row * 62, 184, 52);
    }
    Layer *screen = oa_yui_find_layer("lock_screen");
    if (screen) {
        layout_layer(screen);
    }
}

static const char *lock_user_display(const yui_lock_user_t *user) {
    if (user && user->display[0]) {
        return user->display;
    }
    return user ? user->name : "";
}

static const char *const g_lock_avatar_images[] = {
    "avatars/cat.png", "avatars/dog.png", "avatars/bird.png",
    "avatars/fox.png", "avatars/flower.png", "avatars/sunflower.png",
    "avatars/plant.png", "avatars/mountain.png", "avatars/forest.png",
    "avatars/beach.png", "avatars/lake.png", "avatars/desert.png",
    "avatars/autumn.png",
};

static const char *lock_avatar_for_user(const yui_lock_user_t *user) {
    unsigned int count =
        (unsigned int)(sizeof(g_lock_avatar_images) /
                       sizeof(g_lock_avatar_images[0]));
    unsigned int id = user ? user->avatar_id : 0;
    if (id >= 1 && id <= count) {
        return g_lock_avatar_images[id - 1];
    }
    return g_lock_avatar_images[0];
}

static void lock_set_photo_source(Layer *photo, const char *source) {
    if (!photo || !source || !source[0]) {
        return;
    }
    if (photo->source && strcmp(photo->source, source) == 0) {
        return;
    }
    if (photo->texture) {
        backend_render_text_destroy(photo->texture);
        photo->texture = NULL;
    }
    if (photo->source) {
        free(photo->source);
        photo->source = NULL;
    }
    size_t len = strlen(source) + 1;
    char *copy = (char *)malloc(len);
    if (!copy) {
        return;
    }
    memcpy(copy, source, len);
    photo->source = copy;
    mark_layer_dirty(photo, DIRTY_COLOR | DIRTY_STYLE | DIRTY_TEXT);
}

static void lock_set_initial(Layer *layer, const yui_lock_user_t *user,
                             const char *display) {
    if (!layer || !user) {
        return;
    }
    char initial[2] = {0, 0};
    char ch = (display && display[0]) ? display[0] : '?';
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    }
    initial[0] = ch;
    unsigned int ir = (user->color >> 16) & 0xffU;
    unsigned int ig = (user->color >> 8) & 0xffU;
    unsigned int ib = user->color & 0xffU;
    unsigned int lum = (ir * 299U + ig * 587U + ib * 114U) / 1000U;
    yui_set_text(layer, initial);
    layer->color = lock_color(lum > 185U ? 0x111827U : 0xffffffU, 0xff);
    mark_layer_dirty(layer, DIRTY_TEXT | DIRTY_COLOR);
}

static unsigned int lock_mix_rgb(unsigned int base, unsigned int tint,
                                 int percent) {
    unsigned int br = (base >> 16) & 0xffU;
    unsigned int bg = (base >> 8) & 0xffU;
    unsigned int bb = base & 0xffU;
    unsigned int tr = (tint >> 16) & 0xffU;
    unsigned int tg = (tint >> 8) & 0xffU;
    unsigned int tb = tint & 0xffU;
    unsigned int r = (br * (100 - percent) + tr * percent + 50) / 100;
    unsigned int g = (bg * (100 - percent) + tg * percent + 50) / 100;
    unsigned int b = (bb * (100 - percent) + tb * percent + 50) / 100;
    return (r << 16) | (g << 8) | b;
}

static void render_lock_users(void) {
    const char *theme = oa_yui_theme_name();
    int light = theme && strcmp(theme, "light") == 0;
    layout_lock_users();

    const yui_lock_user_t *selected_user = 0;
    if (g_lock_user_count > 0 && g_lock_selected >= 0 &&
        g_lock_selected < g_lock_user_count) {
        selected_user = &g_lock_users[g_lock_selected];
    }
    Layer *hero_avatar = oa_yui_find_layer("lock_hero_avatar");
    Layer *hero_initial = oa_yui_find_layer("lock_hero_initial");
    Layer *hero_photo = oa_yui_find_layer("lock_hero_photo");
    Layer *hero_name = oa_yui_find_layer("lock_hero_name");
    Layer *subtitle = oa_yui_find_layer("lock_subtitle");
    if (selected_user) {
        const char *display = lock_user_display(selected_user);
        if (hero_avatar) {
            hero_avatar->bg_color = lock_color(0, 0);
            mark_layer_dirty(hero_avatar, DIRTY_COLOR | DIRTY_STYLE);
        }
        lock_set_photo_source(hero_photo, lock_avatar_for_user(selected_user));
        lock_set_initial(hero_initial, selected_user, display);
        if (hero_name) {
            yui_set_text(hero_name, display);
        }
        if (subtitle) {
            yui_set_text(subtitle, lock_role_text(selected_user->role));
        }
    } else {
        if (hero_avatar) {
            hero_avatar->bg_color = lock_color(0, 0);
            mark_layer_dirty(hero_avatar, DIRTY_COLOR | DIRTY_STYLE);
        }
        lock_set_photo_source(hero_photo, g_lock_avatar_images[0]);
        if (hero_initial) {
            yui_set_text(hero_initial, "?");
        }
        if (hero_name) {
            yui_set_text(hero_name, "No accounts");
        }
        if (subtitle) {
            yui_set_text(subtitle, "No accounts available");
        }
    }

    for (int i = 0; i < YUI_LOCK_MAX_USERS; i++) {
        char tile_id[32], avatar_id[32], initial_id[32];
        char photo_id[32], name_id[32], role_id[32];
        oa_snprintf(tile_id, sizeof(tile_id), "lock_user_tile_%d", i);
        oa_snprintf(avatar_id, sizeof(avatar_id), "lock_user_avatar_%d", i);
        oa_snprintf(initial_id, sizeof(initial_id), "lock_user_initial_%d", i);
        oa_snprintf(photo_id, sizeof(photo_id), "lock_user_photo_%d", i);
        oa_snprintf(name_id, sizeof(name_id), "lock_user_name_%d", i);
        oa_snprintf(role_id, sizeof(role_id), "lock_user_role_%d", i);
        Layer *tile = oa_yui_find_layer(tile_id);
        if (!tile) {
            continue;
        }
        if (i >= g_lock_user_count) {
            yui_set_visible(tile, 0);
            continue;
        }
        yui_set_visible(tile, 1);
        const yui_lock_user_t *u = &g_lock_users[i];
        int selected = i == g_lock_selected;
        unsigned int tile_rgb;
        if (selected) {
            tile_rgb = lock_mix_rgb(light ? 0xffffffU : 0x1b2333U,
                                    u->color, light ? 16 : 24);
            tile->bg_color = lock_color(tile_rgb, 0xff);
        } else {
            tile->bg_color = lock_color(0, 0);
        }
        tile->border.width = 0;
        tile->radius = 14;
        mark_layer_dirty(tile, DIRTY_COLOR | DIRTY_STYLE);

        Layer *avatar = oa_yui_find_layer(avatar_id);
        if (avatar) {
            avatar->bg_color = lock_color(0, 0);
            mark_layer_dirty(avatar, DIRTY_COLOR | DIRTY_STYLE);
        }
        const char *display = lock_user_display(u);
        Layer *initial_layer = oa_yui_find_layer(initial_id);
        lock_set_initial(initial_layer, u, display);
        Layer *photo_layer = oa_yui_find_layer(photo_id);
        lock_set_photo_source(photo_layer, lock_avatar_for_user(u));
        Layer *name_layer = oa_yui_find_layer(name_id);
        if (name_layer) {
            yui_set_text(name_layer, display);
            name_layer->color = lock_color(light ? 0x1c1c1eU : 0xf2f2f7U,
                                           0xff);
            mark_layer_dirty(name_layer, DIRTY_TEXT | DIRTY_COLOR);
        }
        Layer *role_layer = oa_yui_find_layer(role_id);
        if (role_layer) {
            unsigned int role_rgb;
            if (selected) {
                role_rgb = light ? 0x3a3a3cU : 0xe2e5ecU;
            } else {
                role_rgb = light ? 0x6e6e73U : 0xa1a1aaU;
            }
            yui_set_text(role_layer, lock_role_text(u->role));
            role_layer->color = lock_color(role_rgb, 0xff);
            mark_layer_dirty(role_layer, DIRTY_TEXT | DIRTY_COLOR);
        }
    }
    Layer *pin = oa_yui_find_layer("lock_pin");
    if (pin) {
        yui_set_text(pin, "");
    }
}

static int lock_avatars_ok(void) {
    if (g_lock_user_count <= 0) {
        return 0;
    }
    for (int i = 0; i < g_lock_user_count; i++) {
        char photo_id[32], initial_id[32];
        oa_snprintf(photo_id, sizeof(photo_id), "lock_user_photo_%d", i);
        oa_snprintf(initial_id, sizeof(initial_id), "lock_user_initial_%d", i);
        Layer *photo = oa_yui_find_layer(photo_id);
        Layer *initial = oa_yui_find_layer(initial_id);
        if (!photo || !photo->source || !photo->source[0] || !initial ||
            !initial->text || !initial->text[0]) {
            return 0;
        }
    }
    Layer *hero_photo = oa_yui_find_layer("lock_hero_photo");
    Layer *hero_initial = oa_yui_find_layer("lock_hero_initial");
    Layer *hero_name = oa_yui_find_layer("lock_hero_name");
    if (!hero_photo || !hero_photo->source || !hero_photo->source[0] ||
        !hero_initial || !hero_initial->text || !hero_initial->text[0] ||
        !hero_name || !hero_name->text || !hero_name->text[0]) {
        return 0;
    }
    if (g_lock_selected >= 0 && g_lock_selected < g_lock_user_count) {
        const char *expect =
            lock_avatar_for_user(&g_lock_users[g_lock_selected]);
        if (strcmp(hero_photo->source, expect) != 0) {
            return 0;
        }
    }
    return 1;
}

static void show_lock_ui(int show) {
    Layer *lock = oa_yui_find_layer("lock_screen");
    (void)js_module_call_event(show ? "shellShowLock" : "shellHideLock",
                               lock);
    oa_yui_render();
}

static void shell_lock_click(const char *id, void *user) {
    (void)id;
    (void)user;
    if (login_request(OA_LGW_OP_LOCK, 0) == 0) {
        g_locked = 1;
        log_line("[yui-shell] lock ok=1\n");
        load_lock_users();
        render_lock_users();
        lock_set_hint("Enter PIN to unlock", 0);
        log_value("[yui-shell] lock users=", g_lock_user_count);
        log_value("[yui-shell] lock avatars ok=", lock_avatars_ok());
        show_lock_ui(1);
    } else {
        log_line("[yui-shell] lock ok=0\n");
    }
}

static void shell_lock_user_click(const char *id, void *user) {
    (void)user;
    if (!id || !id[0]) {
        return;
    }
    int last = (int)strlen(id) - 1;
    if (last < 0 || id[last] < '0' || id[last] > '9') {
        return;
    }
    int index = id[last] - '0';
    if (index < 0 || index >= g_lock_user_count) {
        return;
    }
    g_lock_selected = index;
    render_lock_users();
    lock_set_hint("Enter PIN to unlock", 0);
    oa_yui_render();
    log_value("[yui-shell] lock select uid=", g_lock_users[index].uid);
}

static void shell_unlock_click(const char *id, void *user) {
    (void)id;
    (void)user;
    if (!g_locked) {
        log_line("[yui-shell] unlock ok=0\n");
        return;
    }
    Layer *pin_layer = oa_yui_find_layer("lock_pin");
    const char *pin = (pin_layer && pin_layer->text) ? pin_layer->text : "";
    int current = g_lock_user_count == 0 ||
                  g_lock_selected >= g_lock_user_count ||
                  g_lock_users[g_lock_selected].uid == g_login_uid;
    if (!current) {
        const yui_lock_user_t *target = &g_lock_users[g_lock_selected];
        log_value("[yui-shell] switch request uid=", target->uid);
        int rc = login_switch_request(target->name, pin);
        if (rc == 0) {
            log_line("[yui-shell] switch ok=1\n");
        } else {
            log_line("[yui-shell] switch ok=0\n");
            Layer *lock = oa_yui_find_layer("lock_screen");
            (void)js_module_call_event("shellLockError", lock);
            lock_set_hint("Invalid PIN", 1);
            oa_yui_render();
        }
        return;
    }
    if (login_request(OA_LGW_OP_UNLOCK, pin) == 0) {
        g_locked = 0;
        log_line("[yui-shell] unlock ok=1\n");
        show_lock_ui(0);
    } else {
        log_line("[yui-shell] unlock ok=0\n");
        Layer *lock = oa_yui_find_layer("lock_screen");
        (void)js_module_call_event("shellLockError", lock);
        lock_set_hint("Invalid PIN", 1);
        oa_yui_render();
    }
}

static int (*g_lock_pin_key_handler)(Layer *, KeyEvent *);

static int lock_pin_key_event(Layer *layer, KeyEvent *event) {
    int rc = g_lock_pin_key_handler ? g_lock_pin_key_handler(layer, event) : 0;
    if (event && event->type == KEY_EVENT_DOWN) {
        int key = event->data.key.key_code;
        if (key == '\r' || key == '\n' || key == 13 || key == 1073741912) {
            shell_unlock_click("lock_pin", 0);
            return 1;
        }
    }
    return rc;
}

static void shell_logout_click(const char *id, void *user) {
    (void)id;
    (void)user;
    if (!g_login_ready) {
        log_line("[yui-shell] logout ok=0\n");
        return;
    }
    log_line("[yui-shell] logout request=1\n");
    (void)login_request(OA_LGW_OP_LOGOUT, 0);
    log_line("[yui-shell] logout ok=0\n");
}

static int shell_selftest_mode(void) {
    long fd = (long)oa_open("/ext2/tmp/yui-mode", OA_O_RDONLY, 0);
    if (fd < 0) {
        return 0;
    }
    char buf[16];
    long n = oa_read((int)fd, buf, sizeof(buf) - 1);
    (void)oa_close((int)fd);
    if (n <= 0) {
        return 0;
    }
    buf[n] = 0;
    return strncmp(buf, "selftest", 8) == 0;
}

static int shell_run_interactive(void) {
    for (;;) {
        int events = oa_yui_pump_events();
        if (events > 0) {
            oa_yui_render_dirty();
        }
        oa_sleep_ms(15);
    }
    return 0;
}

int main(void) {
    static const char *required_ids[] = {
        "wallpaper", "menubar", "brand_app", "tray_time",
        "tray_wifi", "tray_volume", "tray_battery", "tray_bluetooth",
        "tray_battery_text", "dock",
        "dock_files", "dock_terminal", "dock_editor", "dock_browser",
        "dock_music", "dock_gallery", "dock_store", "dock_tasks", "dock_settings",
        "quick_panel",
        "dock_active_bg", "dock_dot_0", "dock_dot_1", "dock_dot_2",
        "dock_dot_3", "dock_dot_4", "dock_dot_5", "dock_dot_6",
        "dock_dot_7", "dock_dot_8",
        "app_window", "app_outlet", "win_badge", "win_badge_text",
        "win_title", "win_subtitle", "win_close",
        "win_dot_r", "win_dot_y", "win_dot_g", "win_divider",
        "shell_lock_btn", "shell_logout_btn",
        "lock_screen", "lock_card", "lock_background", "lock_scrim",
        "lock_subtitle",
        "lock_hero_avatar", "lock_hero_initial", "lock_hero_photo",
        "lock_hero_name",
        "lock_accounts_label", "lock_users",
        "lock_user_tile_0", "lock_user_avatar_0", "lock_user_initial_0",
        "lock_user_photo_0",
        "lock_user_name_0", "lock_user_role_0", "lock_user_btn_0",
        "lock_user_tile_1", "lock_user_btn_1",
        "lock_pin", "lock_submit_btn", "lock_hint"
    };

    log_line("[yui-shell] start\n");
    log_value("[yui-shell] uid=", oa_getuid());
    {
        char active_user[48];
        if (oa_active_user(active_user, sizeof(active_user)) > 0) {
            log_line("[yui-shell] active user=");
            log_line(active_user);
            log_line("\n");
        }
    }
    int canary_fd = (int)oa_open("/system/rootkey", OA_O_RDONLY, 0);
    int system_deny = canary_fd < 0;
    if (canary_fd >= 0) {
        oa_close(canary_fd);
    }
    log_value("[yui-shell] system_deny=", system_deny);
    int selftest_mode = shell_selftest_mode();
    long shell_uid = oa_getuid();
    if (shell_uid != 0 && shell_uid != 1000) {
        if (selftest_mode) {
            (void)login_init();
            log_value("[yui-shell] switched uid=", shell_uid);
            oa_sleep_ms(600);
            (void)login_request(OA_LGW_OP_LOGOUT, 0);
            oa_sleep_ms(500);
            oa_poweroff();
            return 0;
        }
        log_value("[yui-shell] switched uid=", shell_uid);
    }
    wait_for_assets();

    int ui_w = UI_W;
    int ui_h = UI_H;
    (void)oa_yui_read_json_size("/apps/yui-shell/ui.json", &ui_w, &ui_h);

    char theme_mode[16];
    if (oa_yui_read_theme_mode("/apps/yui-shell/config.json", theme_mode,
                               sizeof(theme_mode)) != 0) {
        strcpy(theme_mode, "dark");
    }
    char theme_path[128];
    oa_snprintf(theme_path, sizeof(theme_path),
                "/apps/yui-shell/themes/%s.json", theme_mode);
    int rc = oa_yui_load_theme(theme_path);
    if (rc != 0) {
        strcpy(theme_mode, "dark");
        rc = oa_yui_load_theme("/apps/yui-shell/themes/dark.json");
    }
    log_value("[yui-shell] theme load rc=", rc);
    if (rc == 0) {
        rc = oa_yui_set_theme(theme_mode);
        log_value("[yui-shell] theme set rc=", rc);
    }

    rc = -1;
    for (int attempt = 0; attempt < 100; attempt++) {
        rc = oa_yui_init_file_backend("/apps/yui-shell/ui.json",
                                      OA_YUI_BACKEND_XCLIENT, ui_w, ui_h,
                                      NULL, 0, NULL, "YUI Shell");
        if (rc == 0) {
            break;
        }
        oa_sleep_ms(20);
    }
    if (rc != 0) {
        log_value("[yui-shell] init failed=", rc);
        return 1;
    }
    log_line("[yui-shell] backend xclient\n");
    rc = oa_yui_set_fullscreen(1);
    log_value("[yui-shell] fullscreen rc=", rc);

    Layer *root = oa_yui_root();
    if (!root || !root->font || !root->font->default_font) {
        log_line("[yui-shell] ttf font failed\n");
        return 1;
    }
    log_line("[yui-shell] ttf font ok\n");

    int total = (int)(sizeof(required_ids) / sizeof(required_ids[0]));
    int found = 0;
    for (int i = 0; i < total; i++) {
        if (oa_yui_find_layer(required_ids[i])) {
            found++;
        } else {
            log_line("[yui-shell] missing ");
            log_line(required_ids[i]);
            log_line("\n");
        }
    }
    log_value("[yui-shell] layers=", found);
    if (found != total) {
        log_line("[yui-shell] layer check failed\n");
        return 1;
    }

    for (unsigned long i = 0;
         i < sizeof(g_shell_apps) / sizeof(g_shell_apps[0]); i++) {
        (void)oa_yui_on_click(g_shell_apps[i].dock_id, shell_dock_click, NULL);
    }
    (void)oa_yui_on_click("shell_theme_btn", shell_theme_click, NULL);
    (void)oa_yui_on_click("shell_lock_btn", shell_lock_click, NULL);
    (void)oa_yui_on_click("shell_logout_btn", shell_logout_click, NULL);
    (void)oa_yui_on_click("lock_submit_btn", shell_unlock_click, NULL);
    for (int i = 0; i < YUI_LOCK_MAX_USERS; i++) {
        char btn_id[32];
        oa_snprintf(btn_id, sizeof(btn_id), "lock_user_btn_%d", i);
        (void)oa_yui_on_click(btn_id, shell_lock_user_click, NULL);
    }
    Layer *pin_key_layer = oa_yui_find_layer("lock_pin");
    if (pin_key_layer) {
        g_lock_pin_key_handler = pin_key_layer->handle_key_event;
        pin_key_layer->handle_key_event = lock_pin_key_event;
    }
    log_value("[yui-shell] login ready=", login_init());

    oa_yui_render();

    Layer *wallpaper = oa_yui_find_layer("wallpaper");
    if (!wallpaper || !wallpaper->texture) {
        log_line("[yui-shell] wallpaper missing\n");
        return 1;
    }
    int tw = 0, th = 0;
    backend_query_texture(wallpaper->texture, NULL, NULL, &tw, &th);
    log_value("[yui-shell] wallpaper image=", (tw > 0 && th > 0) ? 1 : 0);
    log_value("[yui-shell] wallpaper layer w=", wallpaper->rect.w);
    log_value("[yui-shell] wallpaper layer h=", wallpaper->rect.h);
    if (tw <= 0 || th <= 0 || wallpaper->rect.w != ui_w ||
        wallpaper->rect.h != ui_h) {
        log_line("[yui-shell] wallpaper size mismatch\n");
        return 1;
    }
    log_line("[yui-shell] wallpaper ok\n");

    int js_onload = ui_text_equals("brand_app", "YUI Desktop") &&
                    ui_text_equals("tray_battery_text", "82%");
    log_value("[yui-shell] js onload=", js_onload);
    if (!js_onload) {
        log_line("[yui-shell] js onload failed\n");
        return 1;
    }

    if (!selftest_mode) {
        g_test_mode = 0;
        log_line("[yui-shell] interactive mode\n");
        return shell_run_interactive();
    }

    /* Two applications launched together in preview mode: independent
     * yui-app processes hold two real xserver windows at the same time, and
     * xclient maps the scanout framebuffer to capture the composited screen. */
    g_test_mode = 1;
    g_override_test_name = "preview";
    tap_layer("dock_files");
    long pid_files = g_last_pid;
    tap_layer("dock_terminal");
    long pid_term = g_last_pid;
    g_override_test_name = 0;
    char ready_files[64];
    char ready_term[64];
    char stop_files[64];
    char stop_term[64];
    oa_snprintf(ready_files, sizeof(ready_files),
                YUI_OUT_DIR "/yui-ready-%ld.ok", pid_files);
    oa_snprintf(ready_term, sizeof(ready_term),
                YUI_OUT_DIR "/yui-ready-%ld.ok", pid_term);
    oa_snprintf(stop_files, sizeof(stop_files),
                YUI_OUT_DIR "/yui-stop-%ld.ok", pid_files);
    oa_snprintf(stop_term, sizeof(stop_term),
                YUI_OUT_DIR "/yui-stop-%ld.ok", pid_term);
    int preview_ready = pid_files > 0 && pid_term > 0 &&
                        pid_files != pid_term &&
                        wait_for_marker(ready_files, 15000) &&
                        wait_for_marker(ready_term, 15000);
    int shot_rc = -1;
    if (preview_ready) {
        oa_sleep_ms(120);
        shot_rc = xclient_screen_screenshot(YUI_OUT_DIR "/yui-shell-multi.png");
        log_value("[yui-shell] multi-window screenshot rc=", shot_rc);
    }
    marker_file_create(stop_files);
    marker_file_create(stop_term);
    int files_done = wait_child_ok(pid_files);
    int term_done = wait_child_ok(pid_term);
    (void)oa_unlink(ready_files);
    (void)oa_unlink(ready_term);
    (void)oa_unlink(stop_files);
    (void)oa_unlink(stop_term);
    int multi_ok = preview_ready && shot_rc == 0 &&
                   files_done && term_done;
    log_value("[yui-shell] multi-window ok=", multi_ok);
    if (!multi_ok) {
        log_line("[yui-shell] multi-window failed\n");
        return 1;
    }

    static const char *dock_sequence[] = {
        "dock_files", "dock_terminal", "dock_editor", "dock_browser",
        "dock_music", "dock_gallery", "dock_store", "dock_tasks", "dock_settings"
    };
    int apps_ok = 1;
    for (unsigned long i = 0;
         i < sizeof(dock_sequence) / sizeof(dock_sequence[0]); i++) {
        tap_layer(dock_sequence[i]);
        long pid = g_last_pid;
        if (pid <= 0 || !wait_child_ok(pid)) {
            apps_ok = 0;
            log_value("[yui-shell] app launch failed pid=", pid);
        }
    }
    log_value("[yui-shell] apps ok=", apps_ok);
    if (!apps_ok) {
        log_line("[yui-shell] apps failed\n");
        return 1;
    }

    /* Restore the desktop chrome after the app launches. */
    Layer *root2 = oa_yui_root();
    if (root2) {
        (void)js_module_call_event("shellOnLoad", root2);
    }
    oa_yui_render();

    /* JS tray click toggles the quick settings panel. */
    Layer *panel = oa_yui_find_layer("quick_panel");
    tap_layer("tray_wifi");
    int panel_open = panel && panel->visible == VISIBLE;
    log_value("[yui-shell] tray panel open=", panel_open);
    if (!panel_open) {
        log_line("[yui-shell] tray panel failed\n");
        return 1;
    }
    rc = save_shot("panel");
    log_value("[yui-shell] panel screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] panel screenshot failed\n");
        return 1;
    }
    tap_layer("shell_theme_btn");
    int theme_ok = ui_text_equals("shell_theme_btn", "Theme: Light");
    if (theme_ok) {
        rc = save_shot("panel-light");
        theme_ok = rc == 0;
    }
    tap_layer("shell_theme_btn");
    theme_ok = theme_ok && ui_text_equals("shell_theme_btn", "Theme: Dark");
    log_value("[yui-shell] theme switch ok=", theme_ok);
    if (!theme_ok) {
        log_line("[yui-shell] theme switch failed\n");
        return 1;
    }
    tap_layer("tray_wifi");
    int panel_closed = panel && panel->visible == IN_VISIBLE;
    log_value("[yui-shell] tray panel closed=", panel_closed);
    if (!panel_closed) {
        log_line("[yui-shell] tray panel close failed\n");
        return 1;
    }
    log_line("[yui-shell] tray ok\n");

    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    log_hex("[yui-shell] checksum=", oa_yui_checksum());
    rc = oa_yui_screenshot_png(YUI_OUT_DIR "/yui-shell.png");
    log_value("[yui-shell] screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] screenshot failed\n");
        return 1;
    }

    /* Lock screen via quick panel + MK_EP_LOGIN LOCK/UNLOCK. */
    tap_layer("tray_wifi");
    tap_layer("shell_lock_btn");
    Layer *lock_layer = oa_yui_find_layer("lock_screen");
    int lock_ui_ok = g_locked && lock_layer &&
                     lock_layer->visible == VISIBLE;
    log_value("[yui-shell] lock ui ok=", lock_ui_ok);
    if (!lock_ui_ok) {
        log_line("[yui-shell] lock ui failed\n");
        return 1;
    }
    int lock_multi_ok = g_lock_user_count >= 2;
    log_value("[yui-shell] lock multi ok=", lock_multi_ok);
    if (!lock_multi_ok) {
        log_line("[yui-shell] lock multi failed\n");
        return 1;
    }
    Layer *lock_bg = oa_yui_find_layer("lock_background");
    int lock_bg_ok = lock_bg && lock_bg->texture != NULL;
    log_value("[yui-shell] lock bg ok=", lock_bg_ok);
    if (!lock_bg_ok) {
        log_line("[yui-shell] lock bg failed\n");
        return 1;
    }
    Layer *hero_photo = oa_yui_find_layer("lock_hero_photo");
    Layer *list_photo = oa_yui_find_layer("lock_user_photo_0");
    int lock_photo_ok = hero_photo && hero_photo->texture != NULL &&
                        list_photo && list_photo->texture != NULL;
    log_value("[yui-shell] lock photo ok=", lock_photo_ok);
    if (!lock_photo_ok) {
        log_line("[yui-shell] lock photo failed\n");
        return 1;
    }
    tap_layer("lock_user_btn_1");
    int lock_hero_ok =
        ui_text_equals("lock_hero_name", lock_user_display(&g_lock_users[1])) &&
        hero_photo && hero_photo->texture &&
        hero_photo->source &&
        strcmp(hero_photo->source,
               lock_avatar_for_user(&g_lock_users[1])) == 0;
    tap_layer("lock_user_btn_0");
    lock_hero_ok =
        lock_hero_ok &&
        ui_text_equals("lock_hero_name", lock_user_display(&g_lock_users[0])) &&
        hero_photo && hero_photo->texture &&
        hero_photo->source &&
        strcmp(hero_photo->source,
               lock_avatar_for_user(&g_lock_users[0])) == 0;
    log_value("[yui-shell] lock hero ok=", lock_hero_ok);
    if (!lock_hero_ok) {
        log_line("[yui-shell] lock hero failed\n");
        return 1;
    }
    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    rc = oa_yui_screenshot_png(YUI_OUT_DIR "/yui-shell-lock.png");
    log_value("[yui-shell] lock screenshot rc=", rc);
    if (rc != 0) {
        log_line("[yui-shell] lock screenshot failed\n");
        return 1;
    }

    tap_layer("lock_pin");
    (void)oa_yui_text_input("0000");
    oa_yui_key_event('\r', 1, 0, 0);
    oa_yui_key_event('\r', 0, 0, 0);
    int wrong_denied = g_locked && lock_layer &&
                       lock_layer->visible == VISIBLE;
    log_value("[yui-shell] wrong-pin locked=", wrong_denied);
    if (!wrong_denied) {
        log_line("[yui-shell] wrong pin not rejected\n");
        return 1;
    }

    tap_layer("lock_pin");
    (void)oa_yui_text_input("1234");
    tap_layer("lock_submit_btn");
    int unlocked = !g_locked && lock_layer &&
                   lock_layer->visible == IN_VISIBLE;
    log_value("[yui-shell] unlock ui ok=", unlocked);
    if (!unlocked) {
        log_line("[yui-shell] unlock ui failed\n");
        return 1;
    }

    focus_clear();
    oa_yui_pointer_move(2, 2);
    oa_yui_render();
    log_value("[yui-shell] elapsed ms=", (long)backend_get_ticks());
    log_line("[yui-shell] done\n");

    /* Switch to another user through the lock screen. */
    tap_layer("tray_wifi");
    tap_layer("shell_lock_btn");
    tap_layer("lock_user_btn_1");
    tap_layer("lock_pin");
    (void)oa_yui_text_input("2468");
    tap_layer("lock_submit_btn");
    oa_sleep_ms(1500);
    log_line("[yui-shell] switch failed\n");
    oa_yui_shutdown();
    oa_poweroff();
    return 1;
}
