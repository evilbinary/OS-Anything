# coding:utf-8
# wolfSSL 5.9.6 target script (WOLFSSL_USER_SETTINGS / WOLFCRYPT_ONLY).
target("wolfssl")
set_kind("static")

add_packages(get_config('default_libc'))
add_cflags('-DWOLFSSL_USER_SETTINGS')
add_files('wolfcrypt/src/*.c', 'src/*.c')
add_includedirs('.', 'wolfssl', public=True)
