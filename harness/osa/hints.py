# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

from pathlib import Path

from . import spec, util


def get_hint(project: Path, level: int) -> dict:
    project = Path(project)
    meta = util.project_meta(project)
    root = Path(meta["root"])
    component_id = meta.get("component") or meta["seed"]
    component = spec.load_component(root, component_id)
    teaching = component.get("teaching") or {}
    state = util.load_state(project)

    last = state.get("last_verify") or {}
    failed = [s for s in last.get("suites", []) if not s.get("ok")]
    concept = "scheduling"
    if failed:
        concepts = failed[0].get("concepts") or []
        if concepts:
            concept = concepts[0]

    hints = (teaching.get("hints") or {}).get(concept) or {}
    text = hints.get(str(level)) or hints.get(level)
    if not text:
        text = (
            "先运行 `osa status --json` 看失败的是哪个指标；"
            "再看 `guides/` 里对应的章节。"
        )

    usage = state.setdefault("hints", {})
    usage[str(level)] = int(usage.get(str(level), 0)) + 1
    util.save_state(project, state)
    util.append_event(
        project,
        {
            "ts": util.now_iso(),
            "event": "hint",
            "level": level,
            "concept": concept,
        },
    )

    return util.envelope(
        True,
        "hint",
        data={
            "summary": text,
            "concept": concept,
            "level": level,
        },
        next="build" if level >= 2 else "hint",
    )


def explain(project: Path) -> dict:
    project = Path(project)
    state = util.load_state(project)
    last = state.get("last_verify") or {}

    if last.get("ok"):
        prompt = (
            "用你自己的话解释：你的策略为什么能降低 max_wait，"
            "同时没有把 throughput 拖垮？"
        )
        next_step = "try another workload"
    else:
        failed = [s["id"] for s in last.get("suites", []) if not s.get("ok")]
        prompt = (
            "先别改代码。说说看："
            f"{', '.join(failed) or '当前'} 里哪个指标最差？"
            "你觉得是哪个调度决策导致的？"
        )
        next_step = "hint"

    util.append_event(
        project,
        {"ts": util.now_iso(), "event": "explain", "ok": bool(last.get("ok"))},
    )

    return util.envelope(
        True,
        "explain",
        data={"summary": prompt, "prompt": prompt, "verified": bool(last.get("ok"))},
        next=next_step,
    )
