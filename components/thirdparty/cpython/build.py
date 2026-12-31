#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-30
#
# Minimal static CPython 3.11.9 EL0 build for OS-Anything.
#
# CPython's autoconf build assumes a full POSIX host and a runnable target
# interpreter, so this script compiles a pinned upstream source tree directly
# with the same Linux/AArch64 musl headers used by the other third-party
# components.  Generated configuration (pyconfig.h, builtin module table,
# deep-frozen bootstrap/stdlib modules, path-config stub) lives under
# .cache/thirdparty/cpython/osa-build; the archive is written to
# .cache/thirdparty/cpython/osa-libs/libpython311.a.
from __future__ import annotations

import concurrent.futures
import hashlib
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
COMPONENT_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "harness"))
sys.path.insert(0, str(ROOT / "components" / "thirdparty"))

import thirdparty_toolchain  # noqa: E402
from osa import spec, thirdparty  # noqa: E402

PARSER_SOURCES = [
    "Parser/pegen.c",
    "Parser/pegen_errors.c",
    "Parser/action_helpers.c",
    "Parser/parser.c",
    "Parser/string_parser.c",
    "Parser/peg_api.c",
    "Parser/token.c",
    "Parser/myreadline.c",
    "Parser/tokenizer.c",
]

OBJECT_SOURCES = """
Objects/abstract.c Objects/accu.c Objects/boolobject.c
Objects/bytes_methods.c Objects/bytearrayobject.c Objects/bytesobject.c
Objects/call.c Objects/capsule.c Objects/cellobject.c Objects/classobject.c
Objects/codeobject.c Objects/complexobject.c Objects/descrobject.c
Objects/enumobject.c Objects/exceptions.c Objects/genericaliasobject.c
Objects/genobject.c Objects/fileobject.c Objects/floatobject.c
Objects/frameobject.c Objects/funcobject.c Objects/interpreteridobject.c
Objects/iterobject.c Objects/listobject.c Objects/longobject.c
Objects/dictobject.c Objects/odictobject.c Objects/memoryobject.c
Objects/methodobject.c Objects/moduleobject.c Objects/namespaceobject.c
Objects/object.c Objects/obmalloc.c Objects/picklebufobject.c
Objects/rangeobject.c Objects/setobject.c Objects/sliceobject.c
Objects/structseq.c Objects/tupleobject.c Objects/typeobject.c
Objects/unicodeobject.c Objects/unicodectype.c Objects/unionobject.c
Objects/weakrefobject.c
""".split()

PYTHON_SOURCES = """
Python/_warnings.c Python/Python-ast.c Python/Python-tokenize.c Python/asdl.c
Python/ast.c Python/ast_opt.c Python/ast_unparse.c Python/bltinmodule.c
Python/ceval.c Python/codecs.c Python/compile.c Python/context.c
Python/dynamic_annotations.c Python/errors.c Python/frame.c Python/frozen.c
Python/future.c Python/getargs.c Python/getcompiler.c Python/getcopyright.c
Python/getplatform.c Python/getversion.c Python/hamt.c Python/hashtable.c
Python/import.c Python/importdl.c Python/initconfig.c Python/marshal.c
Python/modsupport.c Python/mysnprintf.c Python/mystrtoul.c
Python/pathconfig.c Python/preconfig.c Python/pyarena.c Python/pyctype.c
Python/pyfpe.c Python/pyhash.c Python/pylifecycle.c Python/pymath.c
Python/pystate.c Python/pythonrun.c Python/pytime.c Python/bootstrap_hash.c
Python/specialize.c Python/structmember.c Python/symtable.c
Python/sysmodule.c Python/thread.c Python/traceback.c Python/getopt.c
Python/pystrcmp.c Python/pystrtod.c Python/pystrhex.c Python/dtoa.c
Python/formatter_unicode.c Python/fileutils.c Python/suggestions.c
Python/dynload_stub.c
""".split()

MODULE_SOURCES = """
Modules/gcmodule.c Modules/getbuildinfo.c
Modules/_io/_iomodule.c Modules/_io/iobase.c Modules/_io/fileio.c
Modules/_io/bufferedio.c Modules/_io/textio.c Modules/_io/bytesio.c
Modules/_io/stringio.c Modules/_abc.c Modules/_codecsmodule.c
Modules/errnomodule.c Modules/signalmodule.c Modules/atexitmodule.c
Modules/faulthandler.c Modules/_tracemalloc.c Modules/_threadmodule.c
Modules/_weakref.c Modules/posixmodule.c
""".split()

CONFIG_C = r'''
#include "Python.h"
extern PyObject* PyMarshal_Init(void);
extern PyObject* PyInit__imp(void);
extern PyObject* PyInit_gc(void);
extern PyObject* PyInit__ast(void);
extern PyObject* PyInit__tokenize(void);
extern PyObject* _PyWarnings_Init(void);
extern PyObject* PyInit__string(void);
extern PyObject* PyInit__io(void);
extern PyObject* PyInit__abc(void);
extern PyObject* PyInit__codecs(void);
extern PyObject* PyInit_errno(void);
extern PyObject* PyInit__thread(void);
extern PyObject* PyInit__weakref(void);
extern PyObject* PyInit_posix(void);
struct _inittab _PyImport_Inittab[] = {
    {"marshal", PyMarshal_Init},
    {"_imp", PyInit__imp},
    {"_ast", PyInit__ast},
    {"_tokenize", PyInit__tokenize},
    {"builtins", NULL},
    {"sys", NULL},
    {"gc", PyInit_gc},
    {"_warnings", _PyWarnings_Init},
    {"_string", PyInit__string},
    {"_io", PyInit__io},
    {"_abc", PyInit__abc},
    {"_codecs", PyInit__codecs},
    {"errno", PyInit_errno},
    {"_thread", PyInit__thread},
    {"_weakref", PyInit__weakref},
    {"posix", PyInit_posix},
    {0, 0}
};
'''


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
    for root in (source, musl_source):
        marker = root / ".osa_third_party.json"
        if marker.is_file():
            digest.update(marker.read_bytes())
    return digest.hexdigest()


def _run(cmd: list[str], *, cwd: Path | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(
        cmd,
        cwd=str(cwd) if cwd else None,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print("usage: build.py <components/thirdparty/cpython>", file=sys.stderr)
        return 2
    component = spec.load_component(ROOT, "cpython")
    source = thirdparty.ensure_component_source(ROOT, component, COMPONENT_DIR)
    musl_component = spec.load_component(ROOT, "musl")
    musl_dir = spec.component_dir(ROOT, "musl")
    musl_source = thirdparty.ensure_component_source(
        ROOT, musl_component, musl_dir
    )

    build_root = ROOT / ".cache" / "thirdparty" / "cpython"
    include_dir = build_root / "osa-build" / "include"
    obj_dir = build_root / "osa-build" / "obj"
    lib_dir = build_root / "osa-libs"
    archive = lib_dir / "libpython311.a"
    stamp_path = build_root / "osa-build" / "cpython.stamp"

    stamp = _stamp_value(source, musl_source)
    if archive.is_file() and stamp_path.is_file():
        if stamp_path.read_text(encoding="utf-8").strip() == stamp:
            print(f"[cpython] up to date: {archive}")
            return 0

    include_dir.mkdir(parents=True, exist_ok=True)
    obj_dir.mkdir(parents=True, exist_ok=True)
    lib_dir.mkdir(parents=True, exist_ok=True)
    for old in obj_dir.glob("*.o"):
        old.unlink()

    config_header = include_dir / "pyconfig.h"
    config_header.write_bytes((COMPONENT_DIR / "port" / "pyconfig.h").read_bytes())
    config_c = build_root / "osa-build" / "config.c"
    config_c.write_text(CONFIG_C, encoding="utf-8", newline="\n")
    deepfreeze_c = build_root / "osa-build" / "deepfreeze.c"
    gen = _run([
        sys.executable,
        str(COMPONENT_DIR / "port" / "gen_deepfreeze.py"),
        str(source),
        str(deepfreeze_c),
    ])
    if gen.returncode != 0:
        print(gen.stdout + gen.stderr, file=sys.stderr)
        return gen.returncode or 1

    sources: list[tuple[Path, str]] = []
    for rel in PARSER_SOURCES + OBJECT_SOURCES + PYTHON_SOURCES + MODULE_SOURCES:
        sources.append((source / rel, rel))
    sources.append((config_c, "config.c"))
    sources.append((COMPONENT_DIR / "port" / "getpath_osa.c", "getpath_osa.c"))
    sources.append((COMPONENT_DIR / "port" / "cpython_osa.c", "cpython_osa.c"))
    sources.append((deepfreeze_c, "deepfreeze.c"))

    includes = [
        include_dir,
        source / "Include",
        source / "Include" / "internal",
        musl_source / "include",
        musl_source / "arch" / "aarch64",
        musl_source / "arch" / "generic",
        ROOT / "components" / "thirdparty" / "musl" / "port" / "include" / "aarch64",
    ]
    base_cflags = [
        *thirdparty_toolchain.ARCH_CFLAGS,
        "-DPy_BUILD_CORE",
        "-DNDEBUG",
        "-ffunction-sections",
        "-fdata-sections",
        "-O2",
    ]
    for inc in includes:
        base_cflags.extend(["-I", str(inc)])

    cc = thirdparty_toolchain.CC
    if not cc:
        print("[cpython] no C compiler found", file=sys.stderr)
        return 1
    jobs = int(os.environ.get("OSA_JOBS") or min(8, os.cpu_count() or 4) or 4)

    def compile_one(item: tuple[Path, str, int]) -> tuple[Path, str, int]:
        src_path, rel, index = item
        obj = obj_dir / f"{index:03d}_{Path(rel).stem}.o"
        flags = list(base_cflags)
        if rel == "deepfreeze.c":
            flags[flags.index("-O2")] = "-O1"
        proc = _run([cc, *flags, "-c", str(src_path), "-o", str(obj)])
        if proc.returncode != 0:
            return obj, f"{rel}:\n{proc.stdout}\n{proc.stderr}", proc.returncode
        return obj, "", 0

    objects: list[Path] = []
    failures: list[str] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        work = [(src, rel, idx) for idx, (src, rel) in enumerate(sources)]
        for obj, error, rc in pool.map(compile_one, work):
            if rc != 0:
                failures.append(error)
                continue
            objects.append(obj)
    if failures:
        for error in failures[:8]:
            print(error, file=sys.stderr)
        return 1

    if archive.exists():
        archive.unlink()
    ar = thirdparty_toolchain.AR
    ar_rsp = lib_dir / "libpython311.rsp"
    arg_list = ["rcs", str(archive), *[str(obj) for obj in objects]]
    if sum(len(arg) + 1 for arg in arg_list) > 24000:
        ar_rsp.write_text("\n".join(str(obj) for obj in objects) + "\n",
                          encoding="utf-8")
        arg_list = ["rcs", str(archive), "@" + str(ar_rsp)]
    proc = _run([ar, *arg_list])
    if proc.returncode != 0:
        print(proc.stdout + proc.stderr, file=sys.stderr)
        return proc.returncode or 1
    if not archive.is_file():
        print(f"[cpython] archive was not produced: {archive}", file=sys.stderr)
        return 1
    stamp_path.write_text(stamp + "\n", encoding="utf-8")
    print(f"[cpython] built {archive} ({len(objects)} objects)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
