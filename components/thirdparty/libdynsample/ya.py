# coding:utf-8
# Minimal shared-library sample for the OS-Anything EL0 dynamic loader.
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
COMPONENT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))
import function as ymake_function  # noqa: E402
import thirdparty_toolchain  # noqa: E402

build = thirdparty_toolchain.paths(
    "libdynsample", COMPONENT, "dynsample", ROOT
)
build.ensure_layout()
thirdparty_toolchain.init("osa-clang")
project(
    "osa-libdynsample",
    version="0.1.0",
    targets=["dyndep", "dynsample"],
    cflags=list(thirdparty_toolchain.ARCH_CFLAGS),
    **build.layout(str(COMPONENT)),
)
set_toolchains("osa-clang")
target("dyndep")
set_kind("shared")
add_files("src/dyndep.c")
ymake_function.target_end()
target("dynsample")
set_kind("shared")
add_deps("dyndep")
add_files("src/dynsample.c")
add_ldflags("-rpath=$ORIGIN")
ymake_function.target_end()
