# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import os
import shutil
import subprocess
from pathlib import Path

from . import builder, util

LAUNCHER_C = r"""#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <process.h>
#else
#include <unistd.h>
#endif

struct component {
    const char *name;
    const char *impl;
    const char *path;
};

static const struct component COMPONENTS[] = {
%TABLE%
};
static const int COMPONENT_COUNT = (int)(sizeof(COMPONENTS) / sizeof(COMPONENTS[0]));

static void base_dir(char *out, size_t n, const char *argv0) {
#ifdef _WIN32
    DWORD len = GetModuleFileNameA(NULL, out, (DWORD)n);
    if (len == 0) {
        snprintf(out, n, ".");
        return;
    }
    for (int i = (int)len - 1; i >= 0; i--) {
        if (out[i] == '\\' || out[i] == '/') {
            out[i] = '\0';
            break;
        }
    }
#elif defined(__linux__)
    ssize_t len = readlink("/proc/self/exe", out, n - 1);
    if (len <= 0) {
        snprintf(out, n, ".");
        return;
    }
    out[len] = '\0';
    char *slash = strrchr(out, '/');
    if (slash) {
        *slash = '\0';
    }
#else
    snprintf(out, n, "%s", argv0);
    char *slash = strrchr(out, '/');
    if (slash) {
        *slash = '\0';
    } else {
        snprintf(out, n, ".");
    }
#endif
}

static void usage(void) {
    printf("usage: sim <component> [args...]\n");
    printf("       sim list\n");
}

int main(int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        usage();
        return 0;
    }

    if (strcmp(argv[1], "list") == 0) {
        for (int i = 0; i < COMPONENT_COUNT; i++) {
            printf("%-12s %-10s %s\n", COMPONENTS[i].name,
                   COMPONENTS[i].impl, COMPONENTS[i].path);
        }
        return 0;
    }

    int idx = -1;
    for (int i = 0; i < COMPONENT_COUNT; i++) {
        if (strcmp(argv[1], COMPONENTS[i].name) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        fprintf(stderr, "unknown component: %s\n", argv[1]);
        usage();
        return 2;
    }

    char base[4096];
    char full[4096];
    base_dir(base, sizeof(base), argv[0]);
    snprintf(full, sizeof(full), "%s/%s", base, COMPONENTS[idx].path);

    char **child = (char **)calloc((size_t)argc, sizeof(char *));
    if (!child) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }
    child[0] = full;
    for (int i = 2; i < argc; i++) {
        child[i - 1] = argv[i];
    }
    child[argc - 1] = NULL;

#ifdef _WIN32
    int rc = _spawnv(_P_WAIT, full, (const char *const *)child);
    free(child);
    if (rc == -1) {
        perror("spawn");
        return 127;
    }
    return rc;
#else
    execv(full, child);
    perror("execv");
    free(child);
    return 127;
#endif
}
"""


def _table(entries: list[tuple[str, str, str]]) -> str:
    lines = []
    for name, impl, path in entries:
        lines.append(f'    {{"{name}", "{impl}", "{path}"}},')
    return "\n".join(lines)


def build_launcher(sim_dir: Path, manifest: dict) -> dict:
    sim_dir = Path(sim_dir)
    entries = []
    for key, entry in (manifest.get("components") or {}).items():
        if not entry.get("ok") or not entry.get("binary"):
            continue
        entries.append((key, entry.get("implementation", "default"), entry["binary"]))

    if not entries:
        return {"ok": False, "skipped": "no built components"}

    env = builder.build_env(sim_dir)
    gcc = shutil.which("gcc", path=env.get("PATH")) or shutil.which("cc", path=env.get("PATH"))
    if not gcc:
        return {"ok": False, "skipped": "no C compiler (gcc/cc)"}

    glue_dir = sim_dir / "glue"
    glue_dir.mkdir(parents=True, exist_ok=True)
    source_path = glue_dir / "sim_launcher.c"
    source_path.write_text(LAUNCHER_C.replace("%TABLE%", _table(entries)), encoding="utf-8")

    target_name = "sim.exe" if os.name == "nt" else "sim"
    target_path = sim_dir / target_name

    proc = subprocess.run(
        [gcc, str(source_path), "-O2", "-o", str(target_path)],
        cwd=sim_dir,
        capture_output=True,
        text=True,
        env=env,
    )
    log_path = glue_dir / "build.log"
    log_path.write_text((proc.stdout or "") + (proc.stderr or ""), encoding="utf-8")

    if proc.returncode != 0:
        return {
            "ok": False,
            "error": f"launcher compile failed ({proc.returncode})",
            "log": str(log_path),
        }

    return {
        "ok": True,
        "kind": "dispatcher",
        "path": target_name,
        "components": [e[0] for e in entries],
        "log": str(log_path),
    }
