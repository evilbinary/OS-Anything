#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-27
#
# Build the minimal Mesa freedreno/msm user-space library.
# Invoked by `osa build` through the mesa-test component prebuild hook.
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[4]
MESA_COMPONENT = ROOT / "components" / "thirdparty" / "mesa"
CACHE = ROOT / ".cache" / "thirdparty" / "mesa"
OUT_DIR = CACHE / "osa-build"
INC_DIR = OUT_DIR / "include"
OBJ_DIR = OUT_DIR / "obj"
ARCHIVE = CACHE / "osa-libs" / "liboa_mesa.a"

sys.path.insert(0, str(ROOT / "harness"))
from osa import spec, thirdparty  # noqa: E402

CC = shutil.which("clang") or "/usr/bin/clang"
AR = shutil.which("llvm-ar") or shutil.which("ar") or "ar"

CFLAGS = [
    "--target=aarch64-none-elf",
    "-march=armv8-a",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-builtin",
    "-fno-pic",
    "-fno-asynchronous-unwind-tables",
    "-O2",
    "-ffunction-sections",
    "-fdata-sections",
    "-D_GNU_SOURCE",
    "-D_POSIX_C_SOURCE=200809L",
    "-D_XOPEN_SOURCE=700",
    "-D__linux__",
    "-DDETECT_ARCH_AARCH64=1",
    "-DHAVE_ENDIAN_H=1",
    "-DHAVE_SYS_MMAN_H=1",
    "-DHAVE_LIBDRM",
    "-DMAJOR_IN_SYSMACROS=1",
    "-DHAVE_PTHREAD=1",
    "-DHAVE_THRD_CREATE=1",
    "-DHAVE_STRUCT_TIMESPEC=1",
    "-DHAVE_FUNC_ATTRIBUTE_PACKED=1",
    "-DHAVE_CLOCK_GETTIME=1",
    "-DHAVE_TIMESPEC_GET=1",
    "-DHAVE_MEMFD_CREATE=1",
    "-DHAVE_GETRANDOM=1",
    "-DHAVE_GETENTROPY=1",
    "-DHAVE_SYSCONF=1",
    "-DHAVE_STRTOD_L=1",
    "-DTHREAD_SANITIZER=0",
    "-DUTIL_ARCH_LITTLE_ENDIAN=1",
    "-DUTIL_ARCH_BIG_ENDIAN=0",
    "-DNO_FORMAT_ASM",
    "-DHAVE_GNU_QSORT_R",
    "-DPACKAGE_VERSION=\"26.2.6\"",
    "-DMESA_LLVM_VERSION_STRING=0",
]

UTIL_SOURCES = [
    "src/util/anon_file.c",
    "src/util/bitscan.c",
    "src/util/blob.c",
    "src/util/build_id.c",
    "src/util/cnd_monotonic.c",
    "src/util/compress.c",
    "src/util/thread_sched.c",
    "src/util/crc32.c",
    "src/util/dag.c",
    "src/util/disk_cache.c",
    "src/util/disk_cache_os.c",
    "src/util/double.c",
    "src/util/fast_idiv_by_const.c",
    "src/util/float8.c",
    "src/util/fossilize_db.c",
    "src/util/futex.c",
    "src/util/half_float.c",
    "src/util/hash_table.c",
    "src/util/helpers.c",
    "src/util/log.c",
    "src/util/lut.c",
    "src/util/memstream.c",
    "src/util/os_file.c",
    "src/util/os_file_notify.c",
    "src/util/os_memory_fd.c",
    "src/util/os_misc.c",
    "src/util/os_socket.c",
    "src/util/os_time.c",
    "src/util/pb_slab.c",
    "src/util/parson.c",
    "src/util/ralloc.c",
    "src/util/rand_xor.c",
    "src/util/range_minimum_query.c",
    "src/util/rb_tree.c",
    "src/util/register_allocate.c",
    "src/util/rgtc.c",
    "src/util/rwlock.c",
    "src/util/set.c",
    "src/util/simple_mtx.c",
    "src/util/slab.c",
    "src/util/softfloat.c",
    "src/util/sparse_array.c",
    "src/util/streaming-load-memcpy.c",
    "src/util/string_buffer.c",
    "src/util/strndup.c",
    "src/util/strtod.c",
    "src/util/u_atomic.c",
    "src/util/u_call_once.c",
    "src/util/u_cpu_detect.c",
    "src/util/u_debug.c",
    "src/util/u_debug_memory.c",
    "src/util/u_debug_stack.c",
    "src/util/u_debug_symbol.c",
    "src/util/u_dl.c",
    "src/util/u_dynarray.c",
    "src/util/u_hash_table.c",
    "src/util/u_idalloc.c",
    "src/util/u_math.c",
    "src/util/u_mm.c",
    "src/util/u_printf.c",
    "src/util/u_process.c",
    "src/util/u_queue.c",
    "src/util/u_range_remap.c",
    "src/util/u_shader_variant_cache.c",
    "src/util/u_string.c",
    "src/util/u_thread.c",
    "src/util/u_vector.c",
    "src/util/u_worklist.c",
    "src/util/vl_zscan_data.c",
    "src/util/vma.c",
    "src/util/cache_ops_aarch64.c",
    "src/util/format_srgb.c",
    "src/util/foot_qsort_r.c",
    "src/c11/impl/time.c",
    "src/util/format/u_format.c",
    "src/util/format/u_format_bptc.c",
    "src/util/format/u_format_etc.c",
    "src/util/format/u_format_fxt1.c",
    "src/util/format/u_format_latc.c",
    "src/util/format/u_format_other.c",
    "src/util/format/u_format_rgtc.c",
    "src/util/format/u_format_s3tc.c",
    "src/util/format/u_format_yuv.c",
    "src/util/format/u_format_zs.c",
    "src/util/blake3/blake3.c",
    "src/util/blake3/blake3_dispatch.c",
    "src/util/blake3/blake3_portable.c",
    "src/util/blake3/blake3_neon.c",
    "src/util/mesa-blake3.c",
]

FREEDRENO_SOURCES = [
    "src/freedreno/common/freedreno_dev_info.c",
    "src/freedreno/common/freedreno_rd_output.c",
    "src/freedreno/common/freedreno_uuid.c",
    "src/freedreno/drm/freedreno_bo.c",
    "src/freedreno/drm/freedreno_bo_cache.c",
    "src/freedreno/drm/freedreno_bo_heap.c",
    "src/freedreno/drm/freedreno_device.c",
    "src/freedreno/drm/freedreno_pipe.c",
    "src/freedreno/drm/freedreno_ringbuffer.c",
    "src/freedreno/drm/freedreno_ringbuffer_sp.c",
    "src/freedreno/drm/msm/msm_bo.c",
    "src/freedreno/drm/msm/msm_device.c",
    "src/freedreno/drm/msm/msm_pipe.c",
    "src/freedreno/drm/msm/msm_ringbuffer.c",
    "src/freedreno/drm/msm/msm_ringbuffer_sp.c",
]


def _run_capture(cmd: list[str], cwd: Path) -> str:
    proc = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"command failed ({proc.returncode}): {' '.join(cmd)}\n{proc.stderr[-2000:]}"
        )
    return proc.stdout


def _ensure_source(component_id: str) -> Path:
    component = spec.load_component(ROOT, component_id)
    component_dir = spec.component_dir(ROOT, component_id)
    return thirdparty.ensure_component_source(ROOT, component, component_dir)


def _write_if_changed(path: Path, content: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    if path.is_file() and path.read_text(encoding="utf-8") == content:
        return
    path.write_text(content, encoding="utf-8")


def _generate_headers(mesa_src: Path) -> None:
    INC_DIR.mkdir(parents=True, exist_ok=True)
    reg_dir = mesa_src / "src" / "freedreno" / "registers"
    common_dir = mesa_src / "src" / "freedreno" / "common"

    a6xx_py = _run_capture(
        [
            sys.executable,
            "gen_header.py",
            "--rnn",
            ".",
            "--xml",
            "adreno/a6xx.xml",
            "py-defines",
        ],
        reg_dir,
    )
    _write_if_changed(INC_DIR / "a6xx.py", a6xx_py)

    devices = _run_capture(
        [
            sys.executable,
            "freedreno_devices.py",
            "-p",
            str(INC_DIR),
        ],
        common_dir,
    )
    _write_if_changed(INC_DIR / "freedreno_devices.h", devices)

    xml_names = [
        "a2xx.xml",
        "a3xx.xml",
        "a4xx.xml",
        "a5xx.xml",
        "a6xx.xml",
        "a6xx_enums.xml",
        "a6xx_descriptors.xml",
        "a7xx_enums.xml",
        "a8xx_enums.xml",
        "a8xx_descriptors.xml",
        "a6xx_gmu.xml",
        "ocmem.xml",
        "adreno_control_regs.xml",
        "adreno_pipe_regs.xml",
        "adreno_common.xml",
        "adreno_pm4.xml",
    ]
    for xml_name in xml_names:
        header = _run_capture(
            [
                sys.executable,
                "gen_header.py",
                "--no-validate",
                "--rnn",
                ".",
                "--xml",
                f"adreno/{xml_name}",
                "c-defines",
            ],
            reg_dir,
        )
        _write_if_changed(INC_DIR / f"{xml_name}.h", header)
    _write_if_changed(INC_DIR / "git_sha1.h", '#define MESA_GIT_SHA1 ""\n')


def key_from_rel(rel: str) -> str:
    return rel.replace("/", "_").replace(".", "_")


def _compile_one(item: tuple[Path, list[str], str]) -> tuple[str, int, str]:
    source, includes, key = item
    obj = OBJ_DIR / f"{key}.o"
    cmd = [CC, *CFLAGS]
    for include in includes:
        cmd += ["-I", include]
    cmd += ["-c", str(source), "-o", str(obj)]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        return (key, proc.returncode, proc.stdout + proc.stderr)
    return (key, 0, "")


def main() -> int:
    mesa_src = _ensure_source("mesa")
    musl_src = _ensure_source("musl")
    zlib_src = _ensure_source("zlib")
    _generate_headers(mesa_src)

    OBJ_DIR.mkdir(parents=True, exist_ok=True)
    ARCHIVE.parent.mkdir(parents=True, exist_ok=True)

    includes = [
        str(INC_DIR),
        str(MESA_COMPONENT / "port" / "include"),
        str(mesa_src / "src"),
        str(mesa_src / "include"),
        str(mesa_src / "include" / "drm-uapi"),
        str(mesa_src / "src" / "gallium" / "include"),
        str(mesa_src / "src" / "gallium" / "auxiliary"),
        str(mesa_src / "src" / "compiler"),
        str(mesa_src / "src" / "compiler" / "nir"),
        str(mesa_src / "src" / "compiler" / "nir" / "gen"),
        str(mesa_src / "src" / "freedreno"),
        str(mesa_src / "src" / "freedreno" / "drm"),
        str(mesa_src / "src" / "freedreno" / "common"),
        str(mesa_src / "src" / "freedreno" / "registers"),
        str(ROOT / "components" / "thirdparty" / "musl" / "port" / "arch"),
        str(ROOT / "components" / "thirdparty" / "musl" / "port" / "override"),
        str(ROOT / "components" / "thirdparty" / "musl" / "port" / "include"),
        str(musl_src / "include"),
        str(musl_src / "arch" / "aarch64"),
        str(musl_src / "arch" / "generic"),
        str(zlib_src),
        str(ROOT / "components" / "runtime" / "liboa-drm" / "include"),
    ]

    jobs: list[tuple[Path, list[str], str]] = []
    sources = [(mesa_src / rel, key_from_rel(rel))
               for rel in UTIL_SOURCES + FREEDRENO_SOURCES]
    sources.append((MESA_COMPONENT / "port" / "mesa_winsys.c", "mesa_winsys"))
    sources.append((MESA_COMPONENT / "port" / "posix_shims.c", "posix_shims"))
    for source, key in sources:
        if not source.is_file():
            print(f"missing Mesa source: {source}", file=sys.stderr)
            return 1
        jobs.append((source, includes, key))

    errors: list[str] = []
    with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 4)) as pool:
        for key, rc, output in pool.map(_compile_one, jobs):
            if rc != 0:
                errors.append(f"=== {key} ===\n{output}")
    if errors:
        print("\n".join(errors[:4]), file=sys.stderr)
        return 1

    objs = sorted(OBJ_DIR.glob("*.o"))
    archive_tmp = ARCHIVE.with_suffix(".a.tmp")
    if archive_tmp.exists():
        archive_tmp.unlink()
    subprocess.run([AR, "rcs", str(archive_tmp), *[str(o) for o in objs]], check=True)
    archive_tmp.replace(ARCHIVE)
    print(f"[mesa] built {ARCHIVE.relative_to(ROOT)} ({len(objs)} objects)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
