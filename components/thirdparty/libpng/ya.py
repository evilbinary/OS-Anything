# coding:utf-8
# *******************************************************************
# * Copyright 2021-present evilbinary
# * 作者: evilbinary on 01/01/20
# * 邮箱: rootdebug@163.com
# ********************************************************************
# YiYiYa-eggs compatible libpng target script (copied/adapted from eggs/libpng).
target("png")
set_kind("static")

add_packages(get_config('default_libc'))
add_deps("zlib")

add_files(
    "png.c",
    "pngerror.c",
    "pngget.c",
    "pngmem.c",
    "pngpread.c",
    "pngread.c",
    "pngrio.c",
    "pngrtran.c",
    "pngrutil.c",
    "pngset.c",
    "pngtrans.c",
    "pngwio.c",
    "pngwrite.c",
    "pngwtran.c",
    "pngwutil.c"
)
add_cflags(' -DPNG_ARM_NEON_OPT=0 ')

add_includedirs(
    '.',
    '../include',
    public = true
)
