# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import subprocess
from pathlib import Path

from . import spec, util
from .builder import build_env


def resolve_binary(project: Path) -> Path | None:
    project = Path(project)
    meta = util.project_meta(project)
    component_id = meta.get("component") or meta["seed"]
    component = spec.load_component(Path(meta["root"]), component_id)
    state = util.load_state(project)
    binary = state.get("binary")
    if binary and Path(binary).is_file():
        return Path(binary)
    return util.find_binary(project, component["id"])


def run_once(project: Path, binary: Path, args: list[str]):
    proc = subprocess.run(
        [str(binary), *args],
        cwd=Path(project),
        capture_output=True,
        text=True,
        env=build_env(Path(project)),
    )
    stdout = proc.stdout or ""
    metrics = None
    for line in reversed(stdout.splitlines()):
        line = line.strip()
        if not line:
            continue
        try:
            metrics = json.loads(line)
            break
        except json.JSONDecodeError:
            continue
    return proc, stdout, metrics


def run(project: Path, args: list[str] | None = None) -> dict:
    project = Path(project)
    binary = resolve_binary(project)
    if binary is None:
        return util.fail(
            "run",
            "OA_NOT_BUILT",
            "no binary found; build the seed first",
            "run `osa build`",
        )

    args = list(args or ["--workload", "two-tasks", "--seed", "1", "--json"])
    proc, stdout, metrics = run_once(project, binary, args)

    run_id = util.new_run_id()
    run_dir = project / "runs" / run_id
    run_dir.mkdir(parents=True, exist_ok=True)
    (run_dir / "stdout.log").write_text(stdout, encoding="utf-8")
    if metrics is not None:
        (run_dir / "metrics.json").write_text(
            json.dumps(metrics, ensure_ascii=False, indent=2), encoding="utf-8"
        )

    state = util.load_state(project)
    state["last_run"] = run_id
    state["last_metrics"] = metrics
    util.save_state(project, state)
    util.append_event(
        project,
        {
            "ts": util.now_iso(),
            "event": "run",
            "run_id": run_id,
            "ok": proc.returncode == 0,
            "metrics": metrics,
        },
    )

    if proc.returncode != 0:
        return util.fail(
            "run",
            "OA_RUN_FAILED",
            f"binary exited with {proc.returncode}",
            f"see {run_dir / 'stdout.log'}",
        )

    return util.envelope(
        True,
        "run",
        run_id=run_id,
        data={
            "summary": _summary(metrics) if metrics else stdout.strip()[:500],
            "metrics": metrics,
            "run_dir": str(run_dir),
        },
        next="verify",
    )


def _summary(metrics: dict | None) -> str:
    if not metrics:
        return "run finished (no JSON metrics)"
    keys = ["workload", "tasks", "completed", "makespan", "throughput",
            "max_wait_ms", "max_wait_short_ms", "p99_latency_ms", "fairness"]
    parts = [f"{k}={metrics[k]}" for k in keys if k in metrics]
    return " ".join(parts)
