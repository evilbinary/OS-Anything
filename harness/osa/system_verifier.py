# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import subprocess
from pathlib import Path

from . import builder, oafs2_image, spec, system_runner, util, verifier


def _export_sim_artifacts(
    sim_dir: Path, disk_path: Path, specs: list
) -> list[dict]:
    exported: list[dict] = []
    root = sim_dir.resolve()
    for item in specs or []:
        if not isinstance(item, dict):
            continue
        guest_path = str(item.get("path") or "")
        output = str(item.get("output") or "")
        if not guest_path or not output:
            continue
        rel = Path(output.replace("\\", "/"))
        if rel.is_absolute() or ".." in rel.parts:
            raise RuntimeError(f"artifact output path is unsafe: {output}")
        out_path = (sim_dir / rel).resolve()
        try:
            out_path.relative_to(root)
        except ValueError as exc:
            raise RuntimeError(f"artifact output escapes sim dir: {output}") from exc
        data = oafs2_image.read_file(disk_path, guest_path)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(data)
        exported.append(
            {
                "path": guest_path,
                "output": rel.as_posix(),
                "file": str(out_path),
                "bytes": len(data),
            }
        )
    return exported


def _verify_wasm_bundle(
    sim_dir: Path, manifest: dict, component: str | None = None
) -> dict:
    from .families import wasm_bundle

    entries = manifest.get("components") or {}
    if component and component not in entries and component not in ("web", "web-runtime"):
        return util.fail(
            "verify-system",
            "OA_NOT_FOUND",
            f"component not in manifest: {component}",
            f"available: {', '.join(entries) or 'web'}",
        )
    root = util.repo_root(sim_dir)
    profile_path = root / "profiles" / str(manifest.get("system") or "") / "system.yml"
    expect = list(manifest.get("expect") or [])
    if profile_path.is_file():
        try:
            profile_verify = util.load_yaml(profile_path).get("verify") or {}
            profile_expect = [
                str(item)
                for item in (profile_verify.get("expect") or [])
                if str(item)
            ]
            if profile_expect:
                expect = profile_expect
        except Exception:
            pass
    node = wasm_bundle._find_node(root)
    if not node:
        return util.fail(
            "verify-system",
            "OA_VERIFY_FAILED",
            "node not found (required to verify wasm-bundle boot script)",
            "install Node.js or set OSA_NODE",
        )
    runner = str((manifest.get("launcher") or {}).get("runner") or "run.cjs")
    log_dir = sim_dir / "verify" / "logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    log_path = log_dir / "web-boot.log"
    proc = subprocess.run(
        [*wasm_bundle._node_command(node), runner],
        cwd=sim_dir,
        env=builder.build_env(sim_dir),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=120,
    )
    output = proc.stdout or ""
    stderr = proc.stderr or ""
    combined_log = output + ("\n" + stderr if stderr else "")
    log_path.write_text(combined_log.strip() + "\n", encoding="utf-8")
    checks = [
        {
            "marker": marker,
            "expect": marker in output,
            "ok": marker in output,
        }
        for marker in expect
    ]
    missing = [item["marker"] for item in checks if not item["ok"]]
    ok = proc.returncode == 0 and not missing
    if proc.returncode != 0:
        checks.append(
            {
                "marker": "exit",
                "actual": proc.returncode,
                "expect": "== 0",
                "ok": False,
            }
        )
    suite_ok = ok
    results = {
        "web": {
            "component": "wasm-web",
            "ok": suite_ok,
            "suites": [
                {
                    "id": "boot-script",
                    "ok": suite_ok,
                    "metrics": {
                        "expect": len(expect),
                        "matched": len(expect) - len(missing),
                    },
                    "evidence": ["verify/logs/web-boot.log"],
                    "concepts": [],
                    "checks": checks,
                    "runs": [{"seed": 1, "ok": suite_ok, "checks": checks}],
                }
            ],
        }
    }
    doc = {
        "apiVersion": "osa/v0",
        "kind": "SystemVerify",
        "system": manifest.get("system"),
        "version": manifest.get("version"),
        "target": manifest.get("target"),
        "ok": ok,
        "components": results,
        "artifacts": [],
    }
    verify_path = sim_dir / "verify.json"
    util.save_yaml(verify_path, doc)
    summary = (
        f"verify-system: {1 if ok else 0}/1 components, "
        f"{1 if ok else 0}/1 suites"
    )
    data = {
        "summary": summary,
        "ok": ok,
        "components": results,
        "artifacts": [],
        "verify_path": str(verify_path),
        "log": str(log_path),
        "missing": missing,
        "expect": expect,
        "output": output,
        "stderr": stderr,
    }
    if ok:
        return util.envelope(True, "verify-system", data=data, next=None)
    return util.envelope(
        False,
        "verify-system",
        data=data,
        error={
            "code": "OA_VERIFY_FAILED",
            "message": "wasm bundle verification failed"
            + (f": missing {', '.join(missing)}" if missing else ""),
            "fix": f"inspect {log_path} or run `node {runner}` in {sim_dir}",
        },
        next=None,
    )


def verify_system(sim_path: Path, component: str | None = None) -> dict:
    sim_dir = system_runner._resolve_sim(Path(sim_path))
    manifest = util.load_yaml(sim_dir / "manifest.yml")
    launcher_kind = str((manifest.get("launcher") or {}).get("kind") or "")
    if manifest.get("kind") == "WasmBundle" or launcher_kind == "wasm-web":
        return _verify_wasm_bundle(sim_dir, manifest, component)
    root = util.repo_root(sim_dir)
    profile_verify: dict = {}
    profile_path = root / "profiles" / str(manifest.get("system") or "") / "system.yml"
    if profile_path.is_file():
        try:
            profile_verify = (util.load_yaml(profile_path).get("verify") or {})
        except Exception:
            profile_verify = {}
    artifact_specs = profile_verify.get("artifacts") or []
    launcher = manifest.get("launcher") or {}
    disk_dump_supported = (
        manifest.get("target") == "host"
        and launcher.get("kind") == "host-os"
        and bool(artifact_specs)
    )

    entries = manifest.get("components") or {}
    if component and component not in entries:
        return util.fail(
            "verify-system",
            "OA_NOT_FOUND",
            f"component not in manifest: {component}",
            f"available: {', '.join(entries)}",
        )

    results = {}
    artifacts: list[dict] = []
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
                disk_path = (
                    sim_dir
                    / "verify"
                    / "disks"
                    / f"{component_id}-{suite['id']}-seed{s}.img"
                )
                command = [
                    str(binary),
                    "--workload",
                    suite["workload"],
                    "--seed",
                    str(s),
                    "--json",
                ]
                if disk_dump_supported:
                    disk_path.parent.mkdir(parents=True, exist_ok=True)
                    command += ["--disk-out", str(disk_path)]
                proc = subprocess.run(
                    command,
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

                if suite_ok and disk_dump_supported:
                    try:
                        exported = _export_sim_artifacts(
                            sim_dir, disk_path, artifact_specs
                        )
                        artifacts.extend(exported)
                        artifacts_ok = len(exported) >= len(artifact_specs)
                        if not artifacts_ok:
                            suite_ok = False
                        checks.append(
                            {
                                "metric": "artifacts",
                                "actual": len(exported),
                                "expect": f">= {len(artifact_specs)}",
                                "ok": artifacts_ok,
                            }
                        )
                        if artifacts_ok:
                            try:
                                disk_path.unlink()
                            except OSError:
                                pass
                    except Exception as exc:
                        suite_ok = False
                        checks.append(
                            {
                                "metric": "artifacts",
                                "actual": str(exc),
                                "expect": "export ok",
                                "ok": False,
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
        "artifacts": artifacts,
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
        "artifacts": artifacts,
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
