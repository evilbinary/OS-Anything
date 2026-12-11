# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import subprocess
from pathlib import Path

from . import builder, util


def _resolve_sim(path: Path) -> Path:
    path = Path(path)
    if (path / "manifest.yml").is_file():
        return path
    if (path / "sim" / "manifest.yml").is_file():
        return path / "sim"
    raise RuntimeError(f"no sim/manifest.yml under {path}")


def _parse_metrics(stdout: str):
    for line in reversed(stdout.splitlines()):
        line = line.strip()
        if not line:
            continue
        try:
            return json.loads(line)
        except json.JSONDecodeError:
            continue
    return None


def run_system(
    sim_path: Path,
    component: str | None = None,
    workload: str | None = None,
    seed: int = 1,
) -> dict:
    sim_path = Path(sim_path)
    sim_dir = _resolve_sim(sim_path)
    manifest = util.load_yaml(sim_dir / "manifest.yml")

    entries = manifest.get("components") or {}
    if component and component not in entries:
        return util.fail(
            "run-system",
            "OA_NOT_FOUND",
            f"component not in manifest: {component}",
            f"available: {', '.join(entries)}",
        )

    results = []
    ok = True

    for key, entry in entries.items():
        if component and key != component:
            continue

        if not entry.get("ok"):
            results.append(
                {
                    "component": key,
                    "ok": False,
                    "skipped": entry.get("skipped") or entry.get("error") or "not built",
                }
            )
            ok = False
            continue

        binary = sim_dir / str(entry["binary"]).replace("\\", "/")
        if not binary.is_file():
            results.append(
                {"component": key, "ok": False, "error": f"binary not found: {binary}"}
            )
            ok = False
            continue

        wl = workload or ((entry.get("smoke") or {}).get("workload"))
        if not wl:
            results.append(
                {"component": key, "ok": False, "error": "no workload (use --workload)"}
            )
            ok = False
            continue

        proc = subprocess.run(
            [str(binary), "--workload", str(wl), "--seed", str(seed), "--json"],
            cwd=sim_dir,
            capture_output=True,
            text=True,
            env=builder.build_env(sim_dir),
        )
        metrics = _parse_metrics(proc.stdout or "")
        run_ok = proc.returncode == 0 and metrics is not None and metrics.get("ok") is True

        results.append(
            {
                "component": key,
                "ok": run_ok,
                "workload": wl,
                "seed": seed,
                "binary": str(binary),
                "metrics": metrics,
            }
        )
        if not run_ok:
            ok = False

    if not results:
        return util.fail("run-system", "OA_NOT_FOUND", "no components selected")

    summary = "; ".join(
        f"{r['component']}: {'ok' if r['ok'] else 'fail'}"
        + (f" ({r.get('workload')})" if r.get("workload") else "")
        for r in results
    )

    data = {
        "summary": summary,
        "sim_dir": str(sim_dir),
        "results": results,
    }

    if ok:
        return util.envelope(True, "run-system", data=data, next=None)

    return util.envelope(
        False,
        "run-system",
        data=data,
        error={
            "code": "OA_RUN_FAILED",
            "message": "some components failed to run",
            "fix": "inspect data.results",
        },
        next=None,
    )
