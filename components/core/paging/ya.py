project("paging", version="0.1.0", desc="OS-Anything paging seed")

# Windows/MinGW: link with gcc instead of raw ld.
set_toolchain_node("gcc", ld="gcc")

target("paging")
add_kind("binary")
add_files("./src/main.c", "./src/sim.c", "./src/vm.c")
add_includedirs("./include")
