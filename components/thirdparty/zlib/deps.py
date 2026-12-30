# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-30
#
# ymake target definition for zlib 1.2.12.  Loaded by zlib/ya.py and by
# dependent third-party projects; `add_deps("zlib")` propagates its public
# include directory automatically.
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
COMPONENT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))
import thirdparty_toolchain  # noqa: E402

_zlib_paths = thirdparty_toolchain.paths("zlib", COMPONENT, "zlib", ROOT)
_zlib_src = _zlib_paths.source("zlib")
_zlib_sources = [
    "adler32.c", "compress.c", "crc32.c", "deflate.c", "gzclose.c",
    "gzlib.c", "gzread.c", "gzwrite.c", "infback.c", "inffast.c",
    "inflate.c", "inftrees.c", "trees.c", "uncompr.c", "zutil.c",
]

target("zlib")
set_kind("static")
add_packages("musl")
add_cflags(*thirdparty_toolchain.ARCH_CFLAGS, "-DHAVE_UNISTD_H=1")
add_files(*[str(_zlib_src / name) for name in _zlib_sources])
add_includedirs(str(_zlib_src))
