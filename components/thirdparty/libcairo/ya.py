# coding:utf-8
# YiYiYa-eggs compatible cairo target script (copied/adapted from eggs/libcairo).
# The upstream source archive still ships X11/XCB/Quartz/GL/test backends
# which YiYiYa pruned from eggs/libcairo/src; exclude the same set here.
import glob
import os

_UNSUPPORTED_SOURCES = {
    'cairo-image-mask-compositor.c',
    'cairo-quartz-font.c',
    'cairo-quartz-image-surface.c',
    'cairo-quartz-surface.c',
    'cairo-xcb-connection-core.c',
    'cairo-xcb-connection-render.c',
    'cairo-xcb-connection-shm.c',
    'cairo-xcb-connection.c',
    'cairo-xcb-resources.c',
    'cairo-xcb-screen.c',
    'cairo-xcb-shm.c',
    'cairo-xcb-surface-core.c',
    'cairo-xcb-surface-render.c',
    'cairo-xcb-surface.c',
    'cairo-xlib-core-compositor.c',
    'cairo-xlib-display.c',
    'cairo-xlib-fallback-compositor.c',
    'cairo-xlib-render-compositor.c',
    'cairo-xlib-screen.c',
    'cairo-xlib-source.c',
    'cairo-xlib-surface-shm.c',
    'cairo-xlib-surface.c',
    'cairo-xlib-visual.c',
    'cairo-xlib-xcb-surface.c',
    'test-base-compositor-surface.c',
    'test-compositor-surface.c',
    'test-null-compositor-surface.c',
    'test-paginated-surface.c',
}

target("cairo")
set_kind("static")

add_packages(get_config('default_libc'))
add_deps("pixman", "freetype", "png", "zlib", "xml2")

add_files(*[
    path for path in sorted(glob.glob('src/*.c'))
    if os.path.basename(path) not in _UNSUPPORTED_SOURCES
])

add_cflags('-DHAVE_CONFIG_H')

add_includedirs(
    '.',        # config.h
    './src',    # <cairo.h> / cairoint.h / cairo-features.h
    public=True
)
