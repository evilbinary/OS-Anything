# coding:utf-8
# mbedTLS 3.6.8 target script (static library built via ymake).
target("mbedtls")
set_kind("static")

add_packages(get_config('default_libc'))
add_files('library/*.c')
add_includedirs('include', 'library', public=True)
