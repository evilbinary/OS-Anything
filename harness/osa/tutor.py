# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

from pathlib import Path

from . import compare as compare_mod, spec, system_runner, util

LOWER_BETTER = {
    "max_wait_ms",
    "max_wait_short_ms",
    "p99_latency_ms",
    "avg_latency_ms",
    "fault_rate",
    "faults",
    "makespan",
}
HIGHER_BETTER = {"throughput", "hits", "fairness"}

PRIMARY_ORDER = [
    "max_wait_ms",
    "max_wait_short_ms",
    "fault_rate",
    "p99_latency_ms",
    "throughput",
    "fairness",
    "avg_latency_ms",
    "faults",
    "hits",
]


def _priority(metric: str) -> int:
    return PRIMARY_ORDER.index(metric) if metric in PRIMARY_ORDER else len(PRIMARY_ORDER)


def _analyze(rows: list[dict]):
    improvements = []
    regressions = []

    for row in rows:
        metric = row["metric"]
        a = row["a"]
        b = row["b"]
        if metric in LOWER_BETTER:
            score = float(a) - float(b)
        elif metric in HIGHER_BETTER:
            score = float(b) - float(a)
        else:
            continue

        item = {
            "metric": metric,
            "from": a,
            "to": b,
            "delta": row["delta"],
            "score": round(score, 6),
        }
        if score > 0:
            improvements.append(item)
        elif score < 0:
            regressions.append(item)

    improvements.sort(key=lambda x: (_priority(x["metric"]), -x["score"]))
    regressions.sort(key=lambda x: (_priority(x["metric"]), x["score"]))
    return improvements, regressions


def _question(improvements: list[dict], regressions: list[dict]) -> str:
    if improvements and regressions:
        imp = improvements[0]
        reg = regressions[0]
        return (
            f"{imp['metric']} 从 {imp['from']} 变成 {imp['to']}，"
            f"但 {reg['metric']} 从 {reg['from']} 变成 {reg['to']}。"
            "为什么会有这个 trade-off？"
        )
    if regressions:
        reg = regressions[0]
        return (
            f"{reg['metric']} 从 {reg['from']} 变成 {reg['to']}。"
            "这个变化是预期的吗？为什么？"
        )
    if improvements:
        imp = improvements[0]
        return (
            f"{imp['metric']} 从 {imp['from']} 变成 {imp['to']}。"
            "为什么这个策略能改善它？"
        )
    return "这次改动没有明显指标变化。你期望它改变什么？"


def _next(component_id: str) -> str:
    if "sched" in component_id:
        return "把 quantum 从 1 改到 4，再 compare；观察 throughput 和 p99 的变化。"
    if "paging" in component_id:
        return "把 frames 从 8 改到 4/16，再 compare；观察 fault_rate 曲线。"
    return "换一个 workload，再 compare。"


def tutor(
    sim_path: Path,
    baseline_path: Path | None = None,
    component: str | None = None,
) -> dict:
    sim_dir = system_runner._resolve_sim(Path(sim_path))
    manifest = util.load_yaml(sim_dir / "manifest.yml")
    root = util.repo_root(sim_dir)
    entries = manifest.get("components") or {}

    results = {}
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
        teaching = comp.get("teaching") or {}
        concepts = [c.get("name", c.get("id")) for c in teaching.get("concepts") or []]

        workload = None
        improvements, regressions = [], []

        if baseline_path is not None:
            workloads = []
            for suite in (teaching.get("verify") or {}).get("suites", []):
                wl = suite.get("workload")
                if wl and wl not in workloads:
                    workloads.append(wl)

            best = None
            for wl in workloads:
                cmp = compare_mod.compare(
                    Path(baseline_path), Path(sim_path), component=key, workload=wl
                )
                if not cmp.get("ok"):
                    continue
                cmp_entry = (cmp.get("data") or {}).get("components", {}).get(key)
                if not cmp_entry or not cmp_entry.get("ok"):
                    continue

                rows = cmp_entry.get("rows") or []
                tracked = LOWER_BETTER | HIGHER_BETTER
                score = sum(abs(float(r["delta"])) for r in rows if r["metric"] in tracked)
                if best is None or score > best[0]:
                    best = (score, wl, rows)

            if best is not None:
                _, workload, rows = best
                improvements, regressions = _analyze(rows)

        if workload is None:
            workload = (entry.get("smoke") or {}).get("workload")

        question = _question(improvements, regressions)
        results[key] = {
            "component": component_id,
            "ok": True,
            "workload": workload,
            "concepts": concepts,
            "improvements": improvements,
            "regressions": regressions,
            "question": question,
            "next": _next(component_id),
        }

    if not results:
        return util.fail("tutor", "OA_NOT_FOUND", "no components selected")

    lines = []
    for key, result in results.items():
        if not result.get("ok"):
            lines.append(f"{key}: skipped ({result.get('skipped')})")
            continue
        lines.append(f"{key} ({result.get('workload')}):")
        for item in result["improvements"][:3]:
            lines.append(f"  improved  {item['metric']}: {item['from']} -> {item['to']}")
        for item in result["regressions"][:3]:
            lines.append(f"  regressed {item['metric']}: {item['from']} -> {item['to']}")
        lines.append(f"  question: {result['question']}")
        lines.append(f"  next: {result['next']}")

    doc = {
        "apiVersion": "osa/v0",
        "kind": "TutorReport",
        "system": manifest.get("system"),
        "version": manifest.get("version"),
        "target": manifest.get("target"),
        "components": results,
    }
    report_path = sim_dir / "tutor.json"
    util.save_yaml(report_path, doc)

    return util.envelope(
        True,
        "tutor",
        data={
            "summary": "\n".join(lines),
            "components": results,
            "report_path": str(report_path),
        },
        next="explain",
    )
