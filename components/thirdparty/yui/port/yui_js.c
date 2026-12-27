/*
 * OS-Anything glue for the upstream YUI JavaScript module (mquickjs).
 *
 * The upstream jsmodule-mquickjs tree keeps its engine, YUI stdlib and
 * JS<->Layer bridge in separate files.  On EL0 we compile those sources
 * directly and provide safe stubs for the optional Socket/Game/Timer/Perf
 * C entry points referenced by the pre-generated stdlib ROM table, plus the
 * YUI stdlib descriptor itself.
 */

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#include "mquickjs.h"
#include "yui_js_compat.h"
#include "libm.h"

/* Match the upstream jsmodule-mquickjs class layout (yui_stdlib.c defines
 * JS_CLASS_YUI / JS_CLASS_COUNT; the Socket class lives at slot +1). */
#define JS_CLASS_SOCKET (JS_CLASS_USER + 1)

#define YUI_JS_STUB(name)                                                   \
    static JSValue name(JSContext *ctx, JSValue *this_val, int argc,        \
                        JSValue *argv)                                      \
    {                                                                       \
        (void)ctx;                                                          \
        (void)this_val;                                                     \
        (void)argc;                                                         \
        (void)argv;                                                         \
        return JS_UNDEFINED;                                                \
    }

/* Optional Game API entry points referenced by yui_stdlib.h. */
YUI_JS_STUB(js_game_input_down)
YUI_JS_STUB(js_game_input_pressed)
YUI_JS_STUB(js_game_input_axis)
YUI_JS_STUB(js_game_input_pointer)
YUI_JS_STUB(js_game_input_mouse_down)
YUI_JS_STUB(js_game_input_mouse_pressed)
YUI_JS_STUB(js_game_camera_follow)
YUI_JS_STUB(js_game_camera_set)
YUI_JS_STUB(js_game_overlaps)
YUI_JS_STUB(js_game_spawn)
YUI_JS_STUB(js_game_spawn_particles)
YUI_JS_STUB(js_game_destroy)
YUI_JS_STUB(js_game_find)
YUI_JS_STUB(js_game_find_by_tag)
YUI_JS_STUB(js_game_find_all_by_tag)
YUI_JS_STUB(js_game_pool_acquire)
YUI_JS_STUB(js_game_pool_release)
YUI_JS_STUB(js_game_play_anim)
YUI_JS_STUB(js_game_load_scene)
YUI_JS_STUB(js_game_clear_scene)
YUI_JS_STUB(js_game_world_to_screen)
YUI_JS_STUB(js_game_audio_play)
YUI_JS_STUB(js_game_audio_play_bgm)
YUI_JS_STUB(js_game_audio_stop_bgm)
YUI_JS_STUB(js_game_debug_set_boxes)
YUI_JS_STUB(js_game_debug_boxes_enabled)

/* Optional Socket API entry points (network is not exposed to EL0 apps). */
YUI_JS_STUB(js_socket_constructor)
YUI_JS_STUB(js_socket_create)
YUI_JS_STUB(js_socket_close)
YUI_JS_STUB(js_socket_shutdown)
YUI_JS_STUB(js_socket_connect)
YUI_JS_STUB(js_socket_bind)
YUI_JS_STUB(js_socket_listen)
YUI_JS_STUB(js_socket_accept)
YUI_JS_STUB(js_socket_getsockname)
YUI_JS_STUB(js_socket_getpeername)
YUI_JS_STUB(js_socket_socketpair)
YUI_JS_STUB(js_socket_setsockopt)
YUI_JS_STUB(js_socket_getsockopt)
YUI_JS_STUB(js_socket_send)
YUI_JS_STUB(js_socket_recv)
YUI_JS_STUB(js_socket_sendto)
YUI_JS_STUB(js_socket_recvfrom)
YUI_JS_STUB(js_socket_inet_addr)
YUI_JS_STUB(js_socket_ntohl)
YUI_JS_STUB(js_socket_make_sockaddr_in)
YUI_JS_STUB(js_timer_dt)
YUI_JS_STUB(js_perf_get_stats)

static void js_socket_finalizer(JSContext *ctx, void *opaque)
{
    (void)ctx;
    (void)opaque;
}

/* The stdlib table references these base helper functions from mqjs_std.c;
 * the headless EL0 runtime needs no REPL loader or host timers yet. */
static JSValue js_gc(JSContext *ctx, JSValue *this_val, int argc,
                     JSValue *argv)
{
    (void)this_val;
    (void)argc;
    (void)argv;
    JS_GC(ctx);
    return JS_UNDEFINED;
}

static JSValue js_load(JSContext *ctx, JSValue *this_val, int argc,
                       JSValue *argv)
{
    (void)ctx;
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_UNDEFINED;
}

static JSValue js_setTimeout(JSContext *ctx, JSValue *this_val, int argc,
                             JSValue *argv)
{
    (void)ctx;
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_UNDEFINED;
}

static JSValue js_clearTimeout(JSContext *ctx, JSValue *this_val, int argc,
                               JSValue *argv)
{
    (void)ctx;
    (void)this_val;
    (void)argc;
    (void)argv;
    return JS_UNDEFINED;
}

#ifndef DT_DIR
#define DT_DIR 4
#endif

/* Compile the upstream YUI stdlib implementation and its pre-generated
 * 64-bit ROM table in the same translation unit (all JS entry points are
 * static, matching upstream yui_stdlib_link.c). */
#include "yui_stdlib.c"
#include "yui_stdlib.h"

void js_module_register_socket_api(JSContext *ctx)
{
    (void)ctx;
}

void js_module_register_game_api(JSContext *ctx)
{
    (void)ctx;
}

void js_run_timers(JSContext *ctx)
{
    (void)ctx;
}

/* mquickjs.c uses libc log2() only for internal hash sizing diagnostics.
 * The EL0 musl profile does not ship log2.c, so route it to mquickjs's own
 * high-quality implementation from libm.c. */
double log2(double x)
{
    return js_log2(x);
}
