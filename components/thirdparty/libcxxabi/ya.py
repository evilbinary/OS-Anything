# coding:utf-8
# LLVM libc++abi 12 static runtime for OS-Anything EL0 (adapted from YiYiYa eggs).
import sys
from pathlib import Path

_root = Path.cwd().resolve()
while _root != _root.parent and not (_root / 'harness' / 'osa').is_dir():
    _root = _root.parent
sys.path.insert(0, str(_root / 'harness'))
from osa import spec, thirdparty  # noqa: E402


def _component_source(component_id):
    comp = spec.load_component(_root, component_id)
    cdir = spec.component_dir(_root, component_id)
    return thirdparty.ensure_component_source(_root, comp, cdir)


_cxx = _component_source('libcxx')
_unwind = _component_source('libunwind')

target("cxxabi")
set_kind("static")

add_packages(get_config('default_libc'))
add_deps("unwind")

add_files('src/*.cpp')

# Keep libc++ headers ahead of the musl include path: libc++'s cstddef/stddef
# wrappers rely on #include_next reaching musl's stddef.h.
_own_includes = [
    str(_cxx / 'include'),
    str(_cxx / 'src' / 'include'),
    str(_unwind / 'include'),
    'include',
]
add_includedirs(*_own_includes, public=True)
add_cxxflags(
    '--target=aarch64-none-elf',
    '-march=armv8-a',
    '-ffreestanding',
    '-fno-stack-protector',
    '-fno-builtin',
    '-fno-asynchronous-unwind-tables',
    '-O2',
    '-D_GNU_SOURCE',
    '-DHAVE_UNISTD_H=1',
    '-fPIC',
    '-std=c++14',
    '-fno-use-cxa-atexit',
    '-fno-threadsafe-statics',
    '-D_LIBCPP_HAS_MUSL_LIBC',
    '-D_LIBCPP_HAS_NO_LIBRARY_ALIGNED_ALLOCATION',
    '-D_LIBCPP_BUILDING_LIBRARY',
    '-D_LIBCXXABI_BUILDING_LIBRARY',
    '-D_LIBCPP_SAFE_STATIC',
    '-D_POSIX_C_SOURCE=200809L',
    '-D_GNU_SOURCE',
    '-DHAVE___CXA_THREAD_ATEXIT_IMPL',
    '-D_LIBCPP_HAS_NO_THREADS',
    '-D_LIBCXXABI_HAS_NO_THREADS',
    '-D_LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS',
)
