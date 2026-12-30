# coding:utf-8
# YiYiYa-eggs compatible wayland-protocols target script.
target("wayland-protocols")
set_kind("static")

add_packages(get_config('default_libc'))
add_deps("wayland")

add_files('gen/*-protocol.c')
add_includedirs('gen', public=True)
