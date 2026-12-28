# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-28

project("shell-sim", version="0.1.0", desc="OS-Anything host shell simulator")

# Windows/MinGW: link with gcc instead of raw ld.
set_toolchain_node("gcc", ld="gcc")

target("shell-sim")
add_kind("binary")
add_files("./src/main.c")
