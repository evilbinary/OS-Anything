# coding:utf-8
# YiYiYa-eggs compatible libuuid target script.  Sources are e2fsprogs
# lib/uuid files (the same ten files as eggs/libuuid/uuid).
target("uuid")
set_kind("static")

add_packages(get_config('default_libc'))

add_files(
    'lib/uuid/compare.c',
    'lib/uuid/gen_uuid.c',
    'lib/uuid/isnull.c',
    'lib/uuid/parse.c',
    'lib/uuid/unpack.c',
    'lib/uuid/clear.c',
    'lib/uuid/copy.c',
    'lib/uuid/pack.c',
    'lib/uuid/unparse.c',
    'lib/uuid/uuid_time.c',
)

add_includedirs(
    'lib/uuid',
    public = true
)
