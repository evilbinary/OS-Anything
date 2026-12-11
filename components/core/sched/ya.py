# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

project("sched", version="0.1.0", desc="OS-Anything scheduler seed")

# Windows/MinGW: link with gcc instead of raw ld.
set_toolchain_node("gcc", ld="gcc")

target("sched")
add_kind("binary")
add_files("./src/main.c", "./src/sim.c", "./src/workload.c", "./src/sched.c")
add_includedirs("./include")
