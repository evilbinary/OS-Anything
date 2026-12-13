# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
from pathlib import Path

from . import image_verifier, spec, system_verifier, util


def _find_nm() -> str | None:
    candidates = [
        shutil.which("llvm-nm"),
        r"E:\soft\msys2\ucrt64\bin\llvm-nm.exe",
        r"C:\msys64\ucrt64\bin\llvm-nm.exe",
        shutil.which("nm"),
    ]
    for candidate in candidates:
        if candidate and Path(candidate).is_file():
            return candidate
    return None


def _symbols(elf: Path) -> set[str]:
    nm = _find_nm()
    if not nm:
        raise RuntimeError("llvm-nm not found")
    proc = subprocess.run(
        [nm, "-g", str(elf)],
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr.strip() or "llvm-nm failed")
    symbols = set()
    for line in proc.stdout.splitlines():
        parts = line.split()
        if len(parts) >= 3 and parts[-2] != "U":
            symbols.add(parts[-1].split("@", 1)[0])
    return symbols


def _plan_components(plan: dict) -> set[str]:
    ids = set()
    for info in (plan.get("components") or {}).values():
        ids.add(spec.component_id_from_source(info["source"]))
    family_build = plan.get("family_build") or {}
    for key in ("boot", "runtime"):
        if family_build.get(key):
            ids.add(str(family_build[key]).split("@", 1)[0])
    platform = plan.get("platform") or {}
    if platform.get("boot"):
        ids.add(str(platform["boot"]).split("@", 1)[0])
    return ids


def find_image(root: Path, component_id: str) -> tuple[Path, Path] | None:
    candidates = []
    for plan_path in root.glob("out/**/plan.yml"):
        try:
            plan = util.load_yaml(plan_path)
        except Exception:
            continue
        if component_id not in _plan_components(plan):
            continue
        image_dir = plan_path.parent / "image"
        if (image_dir / "manifest.yml").is_file():
            candidates.append((plan_path.stat().st_mtime, plan_path, image_dir))
    if not candidates:
        return None
    _, plan_path, image_dir = max(candidates)
    return plan_path, image_dir


def _abi_suites(root: Path, component_id: str, plan_path: Path, image_dir: Path) -> list[dict]:
    plan = util.load_yaml(plan_path)
    component = spec.load_component(root, component_id)
    provided = component.get("provides") or []
    elf = image_dir / "firmware.elf"
    if not elf.is_file():
        return []
    symbols = _symbols(elf)

    suites = []
    log_lines = [f"component: {component_id}", f"elf: {elf}", f"symbols: {len(symbols)}"]
    for iface_id in provided:
        try:
            iface = spec.load_interface(root, iface_id)
        except Exception:
            log_lines.append(f"skip {iface_id}: no ABI contract")
            continue
        compatibility = iface.get("compatibility") or {}
        if compatibility.get("abi") != "function-call":
            log_lines.append(f"skip {iface_id}: abi={compatibility.get('abi')}")
            continue
        missing = []
        for method in iface.get("methods") or []:
            name = method["name"]
            if name not in symbols:
                missing.append(name)
        suites.append(
            {
                "id": f"{iface_id}/abi",
                "kind": "abi",
                "ok": not missing,
                "metrics": {"methods": len(iface.get("methods") or []), "missing": len(missing)},
                "evidence": [],
                "message": "passed" if not missing else "missing: " + ", ".join(missing),
            }
        )
        log_lines.append(f"{iface_id}: methods={len(iface.get('methods') or [])} missing={missing}")

    log_path = image_dir / f"verify-abi-{component_id}.log"
    log_path.write_text("\n".join(log_lines) + "\n", encoding="utf-8")
    for suite in suites:
        suite["evidence"] = [log_path.name]
    return suites


def _find_sim(root: Path, component_id: str) -> Path | None:
    for manifest_path in root.glob("out/**/sim/manifest.yml"):
        try:
            manifest = util.load_yaml(manifest_path)
        except Exception:
            continue
        for entry in (manifest.get("components") or {}).values():
            if entry.get("component") == component_id:
                return manifest_path.parent
    return None


def verify_component(root: Path, component_id: str) -> dict:
    root = Path(root)
    try:
        component = spec.load_component(root, component_id)
    except Exception as exc:
        return util.fail("verify-component", "OA_NOT_FOUND", str(exc))

    suites = []
    image = find_image(root, component_id)
    if image:
        plan_path, image_dir = image
        try:
            suites.extend(_abi_suites(root, component_id, plan_path, image_dir))
        except Exception as exc:
            suites.append(
                {
                    "id": "abi",
                    "kind": "abi",
                    "ok": False,
                    "evidence": [],
                    "message": str(exc),
                }
            )

    teaching = component.get("teaching") or {}
    teaching_suites = (teaching.get("verify") or {}).get("suites") or []
    if teaching_suites:
        sim_dir = _find_sim(root, component_id)
        if sim_dir:
            result = system_verifier.verify_system(sim_dir, component_id)
            if result.get("ok"):
                suites.append(
                    {
                        "id": "teaching",
                        "kind": "benchmark",
                        "ok": True,
                        "evidence": [result.get("data", {}).get("verify_path", "")],
                        "message": result.get("data", {}).get("summary", "passed"),
                    }
                )
            else:
                suites.append(
                    {
                        "id": "teaching",
                        "kind": "benchmark",
                        "ok": False,
                        "evidence": [result.get("data", {}).get("verify_path", "")],
                        "message": result.get("error", {}).get("message", "failed"),
                    }
                )

    if image and not teaching_suites:
        plan_path, image_dir = image
        result = image_verifier.verify_image(image_dir)
        if result.get("ok"):
            suites.append(
                {
                    "id": "system/image",
                    "kind": "boot",
                    "ok": True,
                    "evidence": [result.get("data", {}).get("log", "")],
                    "message": result.get("data", {}).get("summary", "passed"),
                }
            )
        else:
            suites.append(
                {
                    "id": "system/image",
                    "kind": "boot",
                    "ok": False,
                    "evidence": [result.get("data", {}).get("log", "")],
                    "message": result.get("error", {}).get("message", "failed"),
                }
            )

    if not suites:
        return util.fail(
            "verify-component",
            "OA_TEST_REQUIRED",
            f"component {component_id} has no ABI, teaching, or built image test",
            "build a system image that includes it, or add teaching.verify",
        )

    ok = all(s.get("ok") for s in suites)
    run_id = util.new_run_id()
    doc = {
        "apiVersion": "osa/v0",
        "run_id": run_id,
        "seed": f"{component_id}@{component.get('version')}",
        "ok": ok,
        "suites": suites,
    }
    out_dir = root / "out" / "verify"
    out_dir.mkdir(parents=True, exist_ok=True)
    verify_path = out_dir / f"{component_id}.json"
    verify_path.write_text(json.dumps(doc, ensure_ascii=False, indent=2), encoding="utf-8")

    summary = f"verify-component {component_id}: {sum(1 for s in suites if s['ok'])}/{len(suites)} suites"
    data = {
        "summary": summary,
        "ok": ok,
        "component": component_id,
        "suites": suites,
        "verify": str(verify_path),
    }
    if ok:
        return util.envelope(True, "verify-component", run_id=run_id, data=data)
    return util.envelope(
        False,
        "verify-component",
        run_id=run_id,
        data=data,
        error={
            "code": "OA_VERIFY_FAILED",
            "message": summary,
            "fix": "inspect data.suites/evidence",
        },
    )
