# coding:utf-8
# YiYiYa-eggs compatible SDL_gfx target script.
target("sdl-gfx")
set_kind("static")

add_packages(get_config('default_libc'))
add_deps("sdl")

add_files('SDL_rotozoom.c')
add_includedirs('.', public=True)
