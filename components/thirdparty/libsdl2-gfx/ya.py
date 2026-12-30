# coding:utf-8
# YiYiYa-eggs compatible SDL2_gfx target script.
target("sdl2-gfx")
set_kind("static")

add_packages(get_config('default_libc'))
add_deps("sdl2")

add_files('SDL2_rotozoom.c')
add_includedirs('.', public=True)
