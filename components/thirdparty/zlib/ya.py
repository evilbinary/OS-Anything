# coding:utf-8
# *******************************************************************
# * Copyright 2021-present evilbinary
# * 作者: evilbinary on 01/01/20
# * 邮箱: rootdebug@163.com
# ********************************************************************
# YiYiYa-eggs compatible zlib target script (copied/adapted from eggs/libzlib).
target("zlib")
set_kind("static")

add_cflags('-fPIC')

add_packages(get_config('default_libc'))

add_files(
    "adler32.c",
    "compress.c",
    "crc32.c",
    "deflate.c",
    "gzclose.c",
    "gzlib.c",
    "gzread.c",
    "gzwrite.c",
    "infback.c",
    "inffast.c",
    "inflate.c",
    "inftrees.c",
    "trees.c",
    "uncompr.c",
    "zutil.c"
)

add_includedirs(
    '.',
    public=True
)
