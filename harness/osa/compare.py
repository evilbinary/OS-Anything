# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import subprocess
from pathlib import Path

from . import builder, system_runner, util


def _run(sim_dir: Path, entry: dict, workload: str, seed: int):
    binary = sim_dir / str(entry.get("binary", "")).replace("\\", "/")
    if not binary.is_file():
        return False, None, f"binary not found: {binary}"

    proc = subprocess.run(
        [str(binary), "--workload", workload, "--seed", str(seed), "--json"],
        cwd=sim_dir,
        capture_output=True,
        text=True,
        env=builder.build_env(sim_dir),
    )
    metrics = system_runner._parse_metrics(proc.stdout or "")
    ok = proc.returncode == 0 and metrics is not None and metrics.get("ok") is True
    return ok, metrics, None


def _numeric_rows(ma: dict, mb: dict):
    rows = []
    for metric in sorted(set(ma) & set(mb)):
        a = ma[metric]
        b = mb[metric]
        if type(a) in (int, float) and type(b) in (int, float):
            rows.append(
                {
                    "metric": metric,
                    "a": a,
                    "b": b,
                    "delta": round(float(b) - float(a), 6),
                }
            )
    return rows


def compare(
    sim_a: Path,
    sim_b: Path,
    component: str | None = None,
    workload: str | None = None,
    seed: int = 1,
) -> dict:
    a_dir = system_runner._resolve_sim(Path(sim_a))
    b_dir = system_runner._resolve_sim(Path(sim_b))
    a_manifest = util.load_yaml(a_dir / "manifest.yml")
    b_manifest = util.load_yaml(b_dir / "manifest.yml")

    a_comps = a_manifest.get("components") or {}
    b_comps = b_manifest.get("components") or {}
    keys = sorted(set(a_comps) & set(b_comps))

    if component:
        if component not in keys:
            return util.fail(
                "compare",
                "OA_NOT_FOUND",
                f"component not in both bundles: {component}",
                f"common: {', '.join(keys) or '<none>'}",
            )
        keys = [component]

    if not keys:
        return util.fail(
            "compare",
            "OA_NOT_FOUND",
            "no common components between the two bundles",
        )

    results = {}
    ok = True
    compared = 0

    for key in keys:
        ea = a_comps[key]
        eb = b_comps[key]

        if not ea.get("ok") or not eb.get("ok"):
            results[key] = {
                "ok": False,
                "skipped": "one side is not built",
                "a": ea.get("skipped") or ea.get("error"),
                "b": eb.get("skipped") or eb.get("error"),
            }
            continue

        wl = workload or ((ea.get("smoke") or {}).get("workload")) or (
            (eb.get("smoke") or {}).get("workload")
        )
        if not wl:
            results[key] = {"ok": False, "error": "no workload; pass --workload"}
            ok = False
            continue

        ok_a, ma, err_a = _run(a_dir, ea, wl, seed)
        ok_b, mb, err_b = _run(b_dir, eb, wl, seed)

        if not ok_a or not ok_b:
            results[key] = {
                "ok": False,
                "workload": wl,
                "error_a": err_a,
                "error_b": err_b,
            }
            ok = False
            continue

        rows = _numeric_rows(ma, mb)
        results[key] = {
            "ok": True,
            "workload": wl,
            "a": ma,
            "b": mb,
            "rows": rows,
        }
        compared += 1

    if compared == 0:
        return util.fail(
            "compare",
            "OA_RUN_FAILED",
            "no component could be compared",
            "check that both bundles are built and use --component/--workload",
        )

    lines = []
    for key, result in results.items():
        if not result.get("ok"):
            lines.append(f"{key}: skipped/failed")
            continue
        lines.append(f"{key} ({result['workload']}):")
        for row in result["rows"]:
            lines.append(
                f"  {row['metric']:22} {row['a']:>12} -> {row['b']:>12}  ({row['delta']:+.4f})"
            )

    data = {
        "summary": "\n".join(lines),
        "a": str(a_dir),
        "b": str(b_dir),
        "components": results,
    }

    if ok:
        return util.envelope(True, "compare", data=data, next=None)

    return util.envelope(
        False,
        "compare",
        data=data,
        error={
            "code": "OA_RUN_FAILED",
            "message": "some components failed to compare",
            "fix": "inspect data.components",
        },
        next=None,
    )
