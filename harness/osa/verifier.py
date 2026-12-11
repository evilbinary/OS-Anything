# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
from pathlib import Path

from . import runner, spec, util


def parse_budget(expr: str):
    expr = str(expr).strip()
    for op in ("<=", ">=", "==", "<", ">"):
        if expr.startswith(op):
            return op, float(expr[len(op):].strip())
    raise ValueError(f"bad budget expression: {expr!r}")


def check_budget(actual: float, expr: str) -> bool:
    op, expected = parse_budget(expr)
    if op == "<=":
        return actual <= expected
    if op == ">=":
        return actual >= expected
    if op == "==":
        return abs(actual - expected) < 1e-9
    if op == "<":
        return actual < expected
    if op == ">":
        return actual > expected
    return False


def verify(project: Path) -> dict:
    project = Path(project)
    meta = util.project_meta(project)
    root = Path(meta["root"])
    component_id = meta.get("component") or meta["seed"]
    component = spec.load_component(root, component_id)
    teaching = component.get("teaching")
    if not teaching:
        return util.fail(
            "verify",
            "OA_NOT_TEACHABLE",
            f"component {component_id} has no teaching section",
            "run `osa seeds` to find teachable components",
        )
    binary = runner.resolve_binary(project)
    if binary is None:
        return util.fail(
            "verify",
            "OA_NOT_BUILT",
            "no binary found; build the seed first",
            "run `osa build`",
        )

    suites = teaching["verify"]["suites"]
    seeds = teaching["verify"].get("seeds", [1])

    run_id = util.new_run_id()
    run_dir = project / "runs" / run_id
    run_dir.mkdir(parents=True, exist_ok=True)

    results = []
    failed_concepts = []

    for suite in suites:
        suite_ok = True
        suite_runs = []
        last_metrics = None

        for s in seeds:
            proc, stdout, metrics = runner.run_once(
                project,
                binary,
                ["--workload", suite["workload"], "--seed", str(s), "--json"],
            )
            log_path = run_dir / f"{suite['id']}-seed{s}.log"
            log_path.write_text(stdout, encoding="utf-8")

            if proc.returncode != 0 or metrics is None:
                suite_ok = False
                suite_runs.append(
                    {
                        "seed": s,
                        "ok": False,
                        "checks": [
                            {
                                "metric": "exit",
                                "actual": proc.returncode,
                                "expect": "== 0",
                                "ok": False,
                            }
                        ],
                        "stdout": stdout[-500:],
                    }
                )
                continue

            last_metrics = metrics
            checks = []

            completed = metrics.get("completed")
            tasks = metrics.get("tasks")
            completed_ok = completed == tasks
            if not completed_ok:
                suite_ok = False
            checks.append(
                {
                    "metric": "completed",
                    "actual": completed,
                    "expect": f"== {tasks}",
                    "ok": completed_ok,
                }
            )

            for metric, expr in (suite.get("budget") or {}).items():
                actual = metrics.get(metric)
                try:
                    ok = actual is not None and check_budget(float(actual), expr)
                except Exception:
                    ok = False
                if not ok:
                    suite_ok = False
                checks.append(
                    {
                        "metric": metric,
                        "actual": actual,
                        "expect": expr,
                        "ok": ok,
                    }
                )

            suite_runs.append({"seed": s, "ok": all(c["ok"] for c in checks), "checks": checks})

        if not suite_ok:
            for c in suite.get("concepts", []):
                if c not in failed_concepts:
                    failed_concepts.append(c)

        results.append(
            {
                "id": suite["id"],
                "kind": "benchmark",
                "ok": suite_ok,
                "metrics": last_metrics or {},
                "evidence": [f"{suite['id']}-seed{s}.log" for s in seeds],
                "concepts": suite.get("concepts", []),
                "message": "passed" if suite_ok else _failure_message(suite_runs),
            }
        )

    ok = all(r["ok"] for r in results)
    doc = {
        "apiVersion": "osa/v0",
        "run_id": run_id,
        "seed": f"{component['id']}@{component['version']}",
        "ok": ok,
        "suites": results,
        "next": "explain" if ok else "hint",
    }
    verify_path = run_dir / "verify.json"
    verify_path.write_text(json.dumps(doc, ensure_ascii=False, indent=2), encoding="utf-8")

    state = util.load_state(project)
    state["last_verify"] = doc
    state["status"] = "verified" if ok else "failed"
    util.save_state(project, state)
    util.append_event(
        project,
        {
            "ts": util.now_iso(),
            "event": "verify",
            "run_id": run_id,
            "ok": ok,
            "failed_concepts": failed_concepts,
        },
    )

    passed = sum(1 for r in results if r["ok"])
    summary = f"verify: {passed}/{len(results)} suites passed"
    if failed_concepts:
        summary += f"; concepts: {', '.join(failed_concepts)}"

    data = {
        "summary": summary,
        "ok": ok,
        "suites": results,
        "failed_concepts": failed_concepts,
        "verify": str(verify_path),
    }

    if ok:
        return util.envelope(True, "verify", run_id=run_id, data=data, next="explain")

    return util.envelope(
        False,
        "verify",
        run_id=run_id,
        data=data,
        error={
            "code": "OA_VERIFY_FAILED",
            "message": summary,
            "fix": "run `osa status --json`, then `osa hint --level 1`",
        },
        next="hint",
    )


def _failure_message(runs: list[dict]) -> str:
    for run in runs:
        for c in run.get("checks", []):
            if not c["ok"]:
                return f"{c['metric']}: {c['actual']} (expected {c['expect']})"
    return "failed"
