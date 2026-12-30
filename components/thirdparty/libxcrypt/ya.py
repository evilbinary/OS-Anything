# coding:utf-8
# libxcrypt 4.5.2 target script (configure-generated headers in overlay).
target("crypt")
set_kind("static")

add_packages(get_config('default_libc'))
add_cflags('-DHAVE_CONFIG_H=1', '-DIN_LIBCRYPT=1')

add_files(
    'lib/alg-des-tables.c',
    'lib/alg-des.c',
    'lib/alg-gost3411-2012-core.c',
    'lib/alg-gost3411-2012-hmac.c',
    'lib/alg-hmac-sha1.c',
    'lib/alg-md4.c',
    'lib/alg-md5.c',
    'lib/alg-sha1.c',
    'lib/alg-sha256.c',
    'lib/alg-sha512.c',
    'lib/alg-sm3.c',
    'lib/alg-sm3-hmac.c',
    'lib/alg-yescrypt-common.c',
    'lib/alg-yescrypt-opt.c',
    'lib/crypt-bcrypt.c',
    'lib/crypt-des.c',
    'lib/crypt-gensalt-static.c',
    'lib/crypt-gost-yescrypt.c',
    'lib/crypt-sm3-yescrypt.c',
    'lib/crypt-md5.c',
    'lib/crypt-nthash.c',
    'lib/crypt-pbkdf1-sha1.c',
    'lib/crypt-scrypt.c',
    'lib/crypt-sha256.c',
    'lib/crypt-sha512.c',
    'lib/crypt-sm3.c',
    'lib/crypt-static.c',
    'lib/crypt-sunmd5.c',
    'lib/crypt-yescrypt.c',
    'lib/crypt.c',
    'lib/util-base64.c',
    'lib/util-gensalt-sha.c',
    'lib/util-get-random-bytes.c',
    'lib/util-make-failure-token.c',
    'lib/util-xbzero.c',
    'lib/util-xstrcpy.c',
)

add_includedirs('.', 'lib', public=True)
