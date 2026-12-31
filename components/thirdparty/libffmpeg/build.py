#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-30
#
# Minimal FFmpeg 4.4.3 build driver for OS-Anything EL0.
#
# The upstream configure script is very slow in this Windows/cross-clang
# environment (it performs hundreds of compile/link probes), so the generated
# configuration (config.h, component lists, avconfig.h) is kept in
# port/overlay and config.mak is rendered from port/config.mak.in.  The actual
# compile is done by FFmpeg's own Makefile with the OS-Anything clang wrapper,
# matching YiYiYa's complete static configuration (all default codecs,
# demuxers, muxers, parsers, bsfs and protocols; avdevice/avfilter/postproc/
# avresample/programs/doc/asm/pthreads disabled).  The five archives are merged
# into libffmpeg.a for order-independent linking.
from __future__ import annotations

import hashlib
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
COMPONENT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))

import thirdparty_toolchain  # noqa: E402
from osa import spec, thirdparty  # noqa: E402
from osa.families import firmware_image  # noqa: E402

LIBRARIES = ("avformat", "swscale", "avcodec", "swresample", "avutil")


def _digest_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _stamp_value(source: Path, musl_source: Path) -> str:
    digest = hashlib.sha256()
    for path in sorted((COMPONENT_DIR / "port").rglob("*")):
        if path.is_file():
            digest.update(path.relative_to(COMPONENT_DIR).as_posix().encode())
            digest.update(_digest_file(path).encode())
    digest.update(_digest_file(Path(__file__)).encode())
    digest.update(_digest_file(COMPONENT_DIR / "component.yml").encode())
    musl_component = ROOT / "components" / "thirdparty" / "musl" / "component.yml"
    digest.update(_digest_file(musl_component).encode())
    for root in (source, musl_source):
        marker = root / ".osa_third_party.json"
        if marker.is_file():
            digest.update(marker.read_bytes())
    return digest.hexdigest()


def _run(
    cmd: list[str],
    *,
    cwd: Path | None = None,
    env: dict | None = None,
    input_text: str | None = None,
) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        env=env,
        text=True,
        input=input_text,
        capture_output=True,
        encoding="utf-8",
        errors="replace",
    )


def _tool_sibling(name: str) -> str:
    cc = Path(thirdparty_toolchain.CC)
    parent = cc.parent
    for suffix in (".exe", ""):
        candidate = parent / (name + suffix)
        if candidate.is_file():
            return str(candidate)
    return shutil.which(name) or name


def _find_program(names: tuple[str, ...], dirs: tuple[str, ...] = ()) -> Path | None:
    for directory in dirs:
        root = Path(directory)
        for name in names:
            candidate = root / name
            if candidate.is_file():
                return candidate
    for name in names:
        found = shutil.which(name)
        if found:
            return Path(found)
    return None


def _msys_path(path: Path) -> str:
    text = path.resolve().as_posix()
    if os.name == "nt":
        match = re.match(r"^([A-Za-z]):/(.*)$", text)
        if match:
            return f"/{match.group(1).lower()}/{match.group(2)}"
    return text


def _write_if_changed(path: Path, text: str) -> None:
    if path.is_file() and path.read_text(encoding="utf-8") == text:
        return
    path.write_text(text, encoding="utf-8", newline="\n")


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print("usage: build.py <components/thirdparty/libffmpeg>", file=sys.stderr)
        return 2
    component = spec.load_component(ROOT, "libffmpeg")
    source = thirdparty.ensure_component_source(ROOT, component, COMPONENT_DIR)
    musl_component = spec.load_component(ROOT, "musl")
    musl_dir = spec.component_dir(ROOT, "musl")
    musl_source = thirdparty.ensure_component_source(
        ROOT, musl_component, musl_dir
    )
    build_root = ROOT / ".cache" / "thirdparty" / "libffmpeg"
    osa_build = build_root / "osa-build"
    oot = osa_build / "ffmpeg-oot"
    tools = osa_build / "tools"
    lib_dir = build_root / "osa-libs"
    archive = lib_dir / "libffmpeg.a"
    stamp_path = osa_build / "libffmpeg.stamp"

    stamp = _stamp_value(source, musl_source)
    if archive.is_file() and stamp_path.is_file():
        if stamp_path.read_text(encoding="utf-8").strip() == stamp:
            print(f"[libffmpeg] up to date: {archive}")
            return 0

    cc = thirdparty_toolchain.CC
    if not cc or not Path(cc).is_file():
        print("[libffmpeg] C compiler not found", file=sys.stderr)
        return 1
    ar = thirdparty_toolchain.AR
    ranlib = _tool_sibling("llvm-ranlib")
    nm = _tool_sibling("llvm-nm")
    host_cc = cc
    rust_lld = firmware_image._find_rust_lld(os.environ) or "rust-lld"
    make = _find_program(
        ("make.exe", "make"),
        (r"E:\soft\msys2\usr\bin", r"C:\msys64\usr\bin"),
    )
    if make is None:
        print("[libffmpeg] make not found", file=sys.stderr)
        return 1
    msys_bin = make.parent

    shutil.rmtree(oot, ignore_errors=True)
    shutil.rmtree(tools, ignore_errors=True)
    (oot / "ffbuild").mkdir(parents=True, exist_ok=True)
    tools.mkdir(parents=True, exist_ok=True)
    lib_dir.mkdir(parents=True, exist_ok=True)

    # Configure-double stub archive: only used if FFmpeg's make calls the
    # compiler driver in link mode (normally only .a archives are built).
    stub_names = [
        line.strip()
        for line in (COMPONENT_DIR / "port" / "configure_stubs.txt")
        .read_text(encoding="utf-8")
        .splitlines()
        if line.strip()
    ]
    stub_lines = ["    .text"]
    for name in stub_names:
        stub_lines.append(f"    .global {name}")
        stub_lines.append(f"    .type {name}, %function")
    stub_lines.append("osa_cfg_stub:")
    for name in stub_names:
        stub_lines.append(f"{name}:")
    stub_lines += ["    mov x0, #0", "    ret", ""]
    stubs_s = tools / "stubs.S"
    stubs_o = tools / "stubs.o"
    cfg_a = tools / "libosa_cfg.a"
    crt0_c = tools / "crt0_test.c"
    crt0_o = tools / "crt0_test.o"
    _write_if_changed(stubs_s, "\n".join(stub_lines))
    _write_if_changed(crt0_c, "void _start(void)\n{\n    for (;;) {\n    }\n}\n")
    target_cflags = list(thirdparty_toolchain.ARCH_CFLAGS)
    proc = _run([cc, *target_cflags, "-c", str(stubs_s), "-o", str(stubs_o)])
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1
    proc = _run([cc, *target_cflags, "-c", str(crt0_c), "-o", str(crt0_o)])
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1
    if cfg_a.exists():
        cfg_a.unlink()
    proc = _run([ar, "rcs", str(cfg_a), str(stubs_o)])
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1

    # Network stubs and port shim compile directly with the target toolchain.
    musl_inc = [
        musl_source / "include",
        musl_source / "arch" / "aarch64",
        musl_source / "arch" / "generic",
        ROOT / "components" / "thirdparty" / "musl" / "port" / "include" / "aarch64",
    ]
    net_stubs = COMPONENT_DIR / "port" / "ffmpeg_net_stubs.c"
    net_obj = tools / "ffmpeg_net_stubs.o"
    net_a = tools / "libffmpeg_net_stubs.a"
    cmd = [cc, *target_cflags]
    for inc in musl_inc:
        cmd.extend(["-I", str(inc)])
    cmd.extend(["-c", str(net_stubs), "-o", str(net_obj)])
    proc = _run(cmd)
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1
    if net_a.exists():
        net_a.unlink()
    proc = _run([ar, "rcs", str(net_a), str(net_obj)])
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1

    wrapper = tools / "ffwrap.sh"
    wrapper_text = f'''#!/usr/bin/env bash
CLANG="{Path(cc).resolve().as_posix()}"
RUST_LLD="{Path(rust_lld).resolve().as_posix() if Path(rust_lld).is_absolute() else rust_lld}"
CFG_A="{cfg_a.resolve().as_posix()}"
CRT0="{crt0_o.resolve().as_posix()}"
MUSL="{musl_source.resolve().as_posix()}"
PORT="{(ROOT / 'components' / 'thirdparty' / 'musl' / 'port' / 'include' / 'aarch64').resolve().as_posix()}"

mode=link
has_input=0
for a in "$@"; do
    case "$a" in
        -c|-E|-S|-M|-MM|-MMD|-MD) mode=compile ;;
    esac
    case "$a" in
        *.c|*.o|*.S|*.s|*.a) has_input=1 ;;
    esac
done
if [ "$has_input" = "0" ]; then
    mode=compile
fi

if [ "$mode" = "compile" ]; then
    exec "$CLANG" \\
        --target=aarch64-none-elf -march=armv8-a -ffreestanding \\
        -fno-stack-protector -fno-builtin -fno-pic \\
        -fno-asynchronous-unwind-tables -D_GNU_SOURCE -O2 \\
        -I"$MUSL/include" -I"$MUSL/arch/aarch64" \\
        -I"$MUSL/arch/generic" -I"$PORT" "$@"
fi

out=""
inputs=()
while [ $# -gt 0 ]; do
    a="$1"
    shift
    case "$a" in
        -o) out="$1"; shift ;;
        -o*) out="${{a#-o}}" ;;
        *.o|*.a) inputs+=("$a") ;;
        *) ;;
    esac
done
if [ -z "$out" ]; then
    out="a.out"
fi
exec "$RUST_LLD" -flavor gnu --entry=_start \\
    "${{inputs[@]}}" "$CRT0" "$CFG_A" -o "$out"
'''
    _write_if_changed(wrapper, wrapper_text)
    os.chmod(wrapper, 0o755)

    mak_template = (COMPONENT_DIR / "port" / "config.mak.in").read_text(
        encoding="utf-8"
    )
    mak_replacements = {
        "@SRC_PATH@": _msys_path(source),
        "@WRAPPER@": _msys_path(wrapper),
        "@CXX@": _msys_path(Path(cc)),
        "@AR@": _msys_path(Path(ar)),
        "@NM@": _msys_path(Path(nm)),
        "@RANLIB@": _msys_path(Path(ranlib)),
        "@HOSTCC@": _msys_path(Path(host_cc)),
    }
    config_mak = mak_template
    for key, value in mak_replacements.items():
        config_mak = config_mak.replace(key, value)
    _write_if_changed(oot / "ffbuild" / "config.mak", config_mak)
    _write_if_changed(oot / "Makefile", f"include {_msys_path(source)}/Makefile\n")

    env = os.environ.copy()
    env["PATH"] = str(msys_bin) + os.pathsep + env.get("PATH", "")
    env["LC_ALL"] = "C"
    tmp = ROOT / ".osa" / "tmp"
    tmp.mkdir(parents=True, exist_ok=True)
    env["TMPDIR"] = str(tmp)
    env["TMP"] = str(tmp)
    env["TEMP"] = str(tmp)
    jobs = int(os.environ.get("OSA_JOBS") or min(8, os.cpu_count() or 4) or 4)
    log_path = osa_build / "make.log"
    targets = [f"lib{name}/lib{name}.a" for name in LIBRARIES]
    with log_path.open("w", encoding="utf-8", errors="replace") as log:
        proc = subprocess.run(
            [str(make), "-j", str(jobs), *targets],
            cwd=str(oot),
            env=env,
            stdout=log,
            stderr=subprocess.STDOUT,
            text=True,
        )
    if proc.returncode != 0:
        print(f"[libffmpeg] make failed (see {log_path})", file=sys.stderr)
        try:
            lines = log_path.read_text(
                encoding="utf-8", errors="replace"
            ).splitlines()
            print("\n".join(lines[-80:]), file=sys.stderr)
        except OSError:
            pass
        return proc.returncode or 1
    archives = [oot / f"lib{name}" / f"lib{name}.a" for name in LIBRARIES]
    missing = [str(path) for path in archives if not path.is_file()]
    if missing:
        print(f"[libffmpeg] missing archives: {missing}", file=sys.stderr)
        return 1

    if archive.exists():
        archive.unlink()
    mri = ["CREATE " + archive.resolve().as_posix()]
    for path in archives:
        mri.append("ADDLIB " + path.resolve().as_posix())
    mri.append("ADDLIB " + net_a.resolve().as_posix())
    mri += ["SAVE", "END", ""]
    proc = _run([ar, "-M"], cwd=lib_dir, input_text="\n".join(mri))
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1
    if not archive.is_file():
        print(f"[libffmpeg] archive not produced: {archive}", file=sys.stderr)
        return 1
    stamp_path.write_text(stamp + "\n", encoding="utf-8")
    print(f"[libffmpeg] built {archive}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
