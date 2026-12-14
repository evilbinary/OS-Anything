# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-14

project("hello-service", version="0.1.0", desc="OS-Anything hello.v1 component seed")

set_toolchain_node("gcc", ld="gcc")

target("hello-service")
add_kind("binary")
add_files("./src/main.c", "./src/hello_service.c")
add_includedirs("./include")
