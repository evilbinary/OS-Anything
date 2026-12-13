# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import subprocess
from pathlib import Path

from . import builder, spec, system_runner, util, verifier


def verify_system(sim_path: Path, component: str | None = None) -> dict:
    sim_dir = system_runner._resolve_sim(Path(sim_path))
    manifest = util.load_yaml(sim_dir / "manifest.yml")
    root = util.repo_root(sim_dir)

    entries = manifest.get("components") or {}
    if component and component not in entries:
        return util.fail(
            "verify-system",
            "OA_NOT_FOUND",
            f"component not in manifest: {component}",
            f"available: {', '.join(entries)}",
        )

    results = {}
    ok = True
    total_suites = 0
    passed_suites = 0

    for key, entry in entries.items():
        if component and key != component:
            continue

        if not entry.get("ok"):
            results[key] = {
                "component": entry.get("component"),
                "ok": False,
                "skipped": entry.get("skipped") or entry.get("error") or "not built",
            }
            continue

        component_id = entry.get("component")
        comp = spec.load_component(root, component_id)
        teaching = comp.get("teaching")
        if not teaching:
            results[key] = {
                "component": component_id,
                "ok": False,
                "error": "no teaching.verify or interface ABI test",
            }
            ok = False
            continue

        binary = sim_dir / str(entry["binary"]).replace("\\", "/")
        if not binary.is_file():
            results[key] = {
                "component": component_id,
                "ok": False,
                "error": f"binary not found: {binary}",
            }
            ok = False
            continue

        verify_cfg = teaching.get("verify") or {}
        seeds = verify_cfg.get("seeds", [1])
        suite_results = []
        comp_ok = True

        for suite in verify_cfg.get("suites", []):
            total_suites += 1
            suite_ok = True
            suite_runs = []
            last_metrics = None

            for s in seeds:
                proc = subprocess.run(
                    [
                        str(binary),
                        "--workload",
                        suite["workload"],
                        "--seed",
                        str(s),
                        "--json",
                    ],
                    cwd=sim_dir,
                    capture_output=True,
                    text=True,
                    env=builder.build_env(sim_dir),
                )
                log_dir = sim_dir / "verify" / "logs"
                log_dir.mkdir(parents=True, exist_ok=True)
                log_path = log_dir / f"{component_id}-{suite['id']}-seed{s}.log"
                log_path.parent.mkdir(parents=True, exist_ok=True)
                log_path.write_text(proc.stdout or "", encoding="utf-8")

                metrics = system_runner._parse_metrics(proc.stdout or "")
                checks = []

                if proc.returncode != 0 or metrics is None:
                    suite_ok = False
                    checks.append(
                        {
                            "metric": "exit",
                            "actual": proc.returncode,
                            "expect": "== 0",
                            "ok": False,
                        }
                    )
                else:
                    last_metrics = metrics
                    completed_ok = metrics.get("completed") == metrics.get("tasks")
                    if not completed_ok:
                        suite_ok = False
                    checks.append(
                        {
                            "metric": "completed",
                            "actual": metrics.get("completed"),
                            "expect": f"== {metrics.get('tasks')}",
                            "ok": completed_ok,
                        }
                    )
                    for metric, expr in (suite.get("budget") or {}).items():
                        actual = metrics.get(metric)
                        try:
                            check_ok = actual is not None and verifier.check_budget(
                                float(actual), expr
                            )
                        except Exception:
                            check_ok = False
                        if not check_ok:
                            suite_ok = False
                        checks.append(
                            {
                                "metric": metric,
                                "actual": actual,
                                "expect": expr,
                                "ok": check_ok,
                            }
                        )

                suite_runs.append(
                    {
                        "seed": s,
                        "ok": all(c["ok"] for c in checks),
                        "checks": checks,
                    }
                )

            if suite_ok:
                passed_suites += 1
            else:
                comp_ok = False

            suite_results.append(
                {
                    "id": suite["id"],
                    "ok": suite_ok,
                    "metrics": last_metrics or {},
                    "evidence": [f"verify/logs/{component_id}-{suite['id']}-seed{s}.log" for s in seeds],
                    "concepts": suite.get("concepts", []),
                    "runs": suite_runs,
                }
            )

        if not comp_ok:
            ok = False

        results[key] = {
            "component": component_id,
            "ok": comp_ok,
            "suites": suite_results,
        }

    if not results:
        return util.fail("verify-system", "OA_NOT_FOUND", "no components selected")

    doc = {
        "apiVersion": "osa/v0",
        "kind": "SystemVerify",
        "system": manifest.get("system"),
        "version": manifest.get("version"),
        "target": manifest.get("target"),
        "ok": ok,
        "components": results,
    }
    verify_path = sim_dir / "verify.json"
    util.save_yaml(verify_path, doc)

    summary = (
        f"verify-system: {sum(1 for r in results.values() if r.get('ok'))}/{len(results)} "
        f"components, {passed_suites}/{total_suites} suites"
    )
    data = {
        "summary": summary,
        "ok": ok,
        "components": results,
        "verify_path": str(verify_path),
    }

    if ok:
        return util.envelope(True, "verify-system", data=data, next=None)

    return util.envelope(
        False,
        "verify-system",
        data=data,
        error={
            "code": "OA_VERIFY_FAILED",
            "message": summary,
            "fix": "inspect data.components",
        },
        next=None,
    )
