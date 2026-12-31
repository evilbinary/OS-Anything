# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-30
#
# Header/dependency target for the pinned musl source tree.  Loaded into a
# ymake project via includes(); `add_packages("musl")` then propagates the
# musl include dirs to targets that need them.
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[3]
COMPONENT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))
import thirdparty_toolchain  # noqa: E402

_musl_paths = thirdparty_toolchain.paths("musl", COMPONENT, "musl", ROOT)
_musl_src = _musl_paths.source("musl")

target("musl")
set_kind("static")
add_includedirs(
    str(_musl_src / "include"),
    str(_musl_src / "arch" / "aarch64"),
    str(_musl_src / "arch" / "generic"),
    str(ROOT / "components" / "thirdparty" / "musl" / "port" / "include" / "aarch64"),
    str(ROOT / "components" / "thirdparty" / "musl" / "port" / "arch"),
    str(ROOT / "components" / "thirdparty" / "musl" / "port" / "override"),
)
