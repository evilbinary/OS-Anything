# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import os
import platform
import shlex
import shutil
import subprocess
from collections.abc import Callable
from pathlib import Path

from .. import assembly, builder, glue, spec, util

IGNORE = shutil.ignore_patterns(
    ".osa", "build", "runs", "__pycache__", ".cache", "*.o", "*.obj", "*.exe"
)


def _copy_component(src: Path, dst: Path) -> None:
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst, ignore=IGNORE)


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


def _smoke(component: dict, work: Path, binary: Path) -> dict:
    teaching = component.get("teaching")
    if not teaching:
        return {"ok": True, "skipped": "no teaching verify"}

    suite = (teaching.get("verify") or {}).get("suites", [{}])[0]
    workload = suite.get("workload")
    if not workload:
        return {"ok": True, "skipped": "no workload"}

    seed = (teaching.get("verify") or {}).get("seeds", [1])[0]
    args = ["--workload", workload, "--seed", str(seed), "--json"]
    proc = subprocess.run(
        [str(binary), *args],
        cwd=work,
        capture_output=True,
        text=True,
        env=builder.build_env(work),
    )
    metrics = _parse_metrics(proc.stdout or "")
    ok = (
        proc.returncode == 0
        and metrics is not None
        and metrics.get("ok") is True
        and metrics.get("completed") == metrics.get("tasks")
    )
    return {
        "ok": ok,
        "workload": workload,
        "metrics": metrics,
        "stdout": (proc.stdout or "")[-500:],
    }


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
    progress: Callable[[int, str], None] | None = None,
    jobs: int | None = None,
) -> dict:
    root = Path(root)
    out_dir = Path(out_dir)
    sim_dir = out_dir / ("sim" if implementation_name == "default" else f"sim-{implementation_name}")
    build_root = out_dir / "build"
    sim_dir.mkdir(parents=True, exist_ok=True)

    if (plan.get("family_build") or {}).get("user_backend") == "host":
        from . import host_os

        return host_os.build(
            root,
            family,
            system,
            plan,
            toolchain,
            out_dir,
            implementation_name=implementation_name,
            progress=progress,
            jobs=jobs,
        )

    def report(percent: int, label: str) -> None:
        if progress:
            progress(max(0, min(100, percent)), label)

    report(0, "准备组件")
    components = plan.get("components") or {}

    manifest = {
        "apiVersion": "osa/v0",
        "kind": "SimBundle",
        "system": system["metadata"]["name"],
        "version": system["metadata"]["version"],
        "target": system["target"],
        "family": plan["family"],
        "toolchain": plan["toolchain"],
        "implementation": implementation_name,
        "components": {},
    }

    built = 0
    skipped = 0
    errors = []

    total_components = max(1, len(components))
    for index, (key, info) in enumerate(components.items()):
        component_id = spec.component_id_from_source(info["source"])
        report(5 + int(90 * index / total_components), f"构建 {component_id}")
        component = spec.load_component(root, component_id)
        implementations = component.get("implementations") or {}

        if implementation_name not in implementations:
            manifest["components"][key] = {
                "component": component_id,
                "ok": False,
                "skipped": f"no {implementation_name} implementation",
            }
            skipped += 1
            continue

        impl = implementations[implementation_name]
        baseline = (implementations.get("baseline") or {}).get("source")
        impl_source = impl.get("source")

        work = build_root / f"{component_id}-{implementation_name}"
        component_path = root / info["source"]
        if not (component_path / "component.yml").is_file():
            component_path = spec.component_dir(root, component_id)
        _copy_component(component_path, work)

        if baseline and impl_source and baseline != impl_source:
            target = work / baseline
            source = work / impl_source
            if not source.is_file():
                manifest["components"][key] = {
                    "component": component_id,
                    "ok": False,
                    "error": f"missing implementation source: {impl_source}",
                }
                errors.append(f"{component_id}: missing {impl_source}")
                continue
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)

        build_target = component_id.rsplit("/", 1)[-1]
        command = toolchain["build"]["command"].replace("{target}", build_target)
        proc = subprocess.run(
            command,
            cwd=work,
            shell=True,
            capture_output=True,
            text=True,
            env=builder.build_env(work),
        )
        log_path = work / ".build.log"
        log_path.write_text((proc.stdout or "") + (proc.stderr or ""), encoding="utf-8")

        if proc.returncode != 0:
            manifest["components"][key] = {
                "component": component_id,
                "ok": False,
                "implementation": implementation_name,
                "error": f"build failed ({proc.returncode})",
                "log": str(log_path),
            }
            errors.append(f"{component_id}: build failed")
            continue

        binary = util.find_binary(work, component_id)
        if binary is None:
            manifest["components"][key] = {
                "component": component_id,
                "ok": False,
                "implementation": implementation_name,
                "error": "binary not found",
                "log": str(log_path),
            }
            errors.append(f"{component_id}: binary not found")
            continue

        smoke = _smoke(component, work, binary)

        dest_dir = sim_dir / component_id
        dest_dir.mkdir(parents=True, exist_ok=True)
        dest = dest_dir / binary.name
        shutil.copy2(binary, dest)

        entry = {
            "component": component_id,
            "ok": smoke["ok"],
            "implementation": implementation_name,
            "source": impl_source,
            "binary": dest.relative_to(sim_dir).as_posix(),
            "smoke": smoke,
        }
        manifest["components"][key] = entry

        if smoke["ok"]:
            built += 1
        else:
            errors.append(f"{component_id}: smoke test failed")

    manifest["built"] = built
    manifest["skipped"] = skipped

    launcher = glue.build_launcher(sim_dir, manifest)
    manifest["launcher"] = launcher
    if launcher.get("error"):
        errors.append(f"launcher: {launcher['error']}")

    report(100, "完成")
    manifest["ok"] = not errors and built > 0
    manifest_path = sim_dir / "manifest.yml"
    util.save_yaml(manifest_path, manifest)

    return {
        "ok": manifest["ok"],
        "built": built,
        "skipped": skipped,
        "errors": errors,
        "manifest": manifest,
        "manifest_path": str(manifest_path),
        "sim_dir": str(sim_dir),
        "launcher": launcher,
    }
