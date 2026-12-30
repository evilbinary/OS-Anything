# coding:utf-8
# LLVM libunwind 12 static runtime for OS-Anything EL0 (AArch64 baremetal).
target("unwind")
set_kind("static")

add_packages(get_config('default_libc'))

add_files(
    'src/libunwind.cpp',
    'src/Unwind-EHABI.cpp',
    'src/Unwind-seh.cpp',
    'src/UnwindLevel1.c',
    'src/UnwindLevel1-gcc-ext.c',
    'src/Unwind-sjlj.c',
    'src/UnwindRegistersRestore.S',
    'src/UnwindRegistersSave.S',
)

add_includedirs(
    'include',
    'src',
    public=True,
)
add_cflags(
    '-D_LIBUNWIND_IS_BAREMETAL=1',
    '-DNDEBUG',
    '-fPIC',
)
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
    '-std=c++11',
    '-fno-exceptions',
    '-fno-rtti',
    '-D_LIBUNWIND_IS_BAREMETAL=1',
    '-DNDEBUG',
)
