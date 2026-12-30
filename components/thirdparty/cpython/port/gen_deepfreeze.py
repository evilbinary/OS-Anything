#!/usr/bin/env python3
"""Generate Python/deepfreeze/deepfreeze.c for the OS-Anything CPython port.

Runs on the host interpreter (must match CPython 3.11 bytecode).  Frozen
modules cover the bootstrap standard library plus the minimal encodings
package needed for sys.stdio text streams.
"""
from __future__ import annotations

import sys
from pathlib import Path

MODULES = [
    ("importlib._bootstrap", "Lib/importlib/_bootstrap.py"),
    ("importlib._bootstrap_external", "Lib/importlib/_bootstrap_external.py"),
    ("zipimport", "Lib/zipimport.py"),
    ("abc", "Lib/abc.py"),
    ("codecs", "Lib/codecs.py"),
    ("io", "Lib/io.py"),
    ("_collections_abc", "Lib/_collections_abc.py"),
    ("_sitebuiltins", "Lib/_sitebuiltins.py"),
    ("genericpath", "Lib/genericpath.py"),
    ("ntpath", "Lib/ntpath.py"),
    ("posixpath", "Lib/posixpath.py"),
    ("os", "Lib/os.py"),
    ("site", "Lib/site.py"),
    ("stat", "Lib/stat.py"),
    ("importlib.util", "Lib/importlib/util.py"),
    ("importlib.machinery", "Lib/importlib/machinery.py"),
    ("runpy", "Lib/runpy.py"),
    ("encodings", "Lib/encodings/__init__.py"),
    ("encodings.aliases", "Lib/encodings/aliases.py"),
    ("encodings.utf_8", "Lib/encodings/utf_8.py"),
    ("encodings.ascii", "Lib/encodings/ascii.py"),
    ("encodings.latin_1", "Lib/encodings/latin_1.py"),
    ("__hello__", "Lib/__hello__.py"),
    ("__phello__", "Lib/__phello__/__init__.py"),
    ("__phello__.ham", "Lib/__phello__/ham/__init__.py"),
    ("__phello__.ham.eggs", "Lib/__phello__/ham/eggs.py"),
    ("__phello__.spam", "Lib/__phello__/spam.py"),
    ("frozen_only", "Tools/freeze/flag.py"),
]


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: gen_deepfreeze.py <cpython-source> <output.c>",
              file=sys.stderr)
        return 2
    if sys.version_info[:2] != (3, 11):
        print(
            f"CPython 3.11 port requires a Python 3.11 host interpreter, got "
            f"{sys.version_info.major}.{sys.version_info.minor}",
            file=sys.stderr,
        )
        return 1
    root = Path(sys.argv[1]).resolve()
    output = Path(sys.argv[2])
    output.parent.mkdir(parents=True, exist_ok=True)
    sys.path.insert(0, str(root / "Tools" / "scripts"))
    import deepfreeze as df

    with output.open("w", encoding="utf-8", newline="\n") as stream:
        printer = df.Printer(stream)
        for name, rel in MODULES:
            source = (root / rel).read_text(encoding="utf-8")
            code = compile(source, f"<frozen {name}>", "exec")
            printer.generate_file(name, code)
        with printer.block("void\n_Py_Deepfreeze_Fini(void)"):
            for line in printer.deallocs:
                printer.write(line)
        with printer.block("int\n_Py_Deepfreeze_Init(void)"):
            for line in printer.interns:
                with printer.block(f"if ({line} < 0)"):
                    printer.write("return -1;")
            printer.write("return 0;")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
