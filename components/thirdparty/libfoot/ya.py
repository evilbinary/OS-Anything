# coding:utf-8
# YiYiYa-eggs compatible libfoot target script.
target("foot")
set_kind("static")

add_cflags('-fPIC')
add_packages(get_config('default_libc'))
add_files("*.c")
add_includedirs('.', public=True)
