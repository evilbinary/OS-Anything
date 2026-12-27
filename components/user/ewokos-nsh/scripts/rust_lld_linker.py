#!/usr/bin/env python3
# Minimal cross-platform linker wrapper for `cargo build --target
# aarch64-unknown-linux-musl` when compiling a staticlib whose dependency tree
# contains an unused cdylib (e.g., oxc_sourcemap).  Strips -lgcc_s and -lc so
# rust-lld can emit the unused .so without a Linux sysroot; the real EwokOS ELF
# link is done separately by aarch64-none-elf-ld.
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path


def _rust_lld(rustc: str) -> Path:
    version = subprocess.check_output([rustc, "-vV"], text=True, encoding="utf-8")
    host = ""
    for line in version.splitlines():
        if line.startswith("host: "):
            host = line.split(":", 1)[1].strip()
            break
    sysroot = Path(
        subprocess.check_output(
            [rustc, "--print", "sysroot"], text=True, encoding="utf-8"
        ).strip()
    )
    names = ["rust-lld.exe", "rust-lld"] if os.name == "nt" else ["rust-lld"]
    if host:
        for name in names:
            candidate = sysroot / "lib" / "rustlib" / host / "bin" / name
            if candidate.is_file():
                return candidate
    for name in names:
        matches = list((sysroot / "lib" / "rustlib").glob(f"*/bin/{name}"))
        if matches:
            return matches[0]
    raise RuntimeError("rust-lld not found in rustc sysroot")


def main() -> int:
    rustc = shutil.which("rustc") or "rustc"
    lld = _rust_lld(rustc)
    args = [arg for arg in sys.argv[1:] if arg not in ("-lgcc_s", "-lc", "-Bdynamic")]
    env = os.environ.copy()
    lib_dir = str(lld.parents[4] / "lib")
    key = {
        "darwin": "DYLD_LIBRARY_PATH",
        "win32": "PATH",
    }.get(sys.platform, "LD_LIBRARY_PATH")
    existing = env.get(key, "")
    env[key] = lib_dir + (os.pathsep + existing if existing else "")
    return subprocess.call([str(lld), *args], env=env)


if __name__ == "__main__":
    raise SystemExit(main())
