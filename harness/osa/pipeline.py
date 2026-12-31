# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import subprocess
from collections.abc import Callable
from pathlib import Path

from . import builder, compose as compose_mod, image_verifier, interface_verifier, screenshot as screenshot_mod, spec, system_verifier, util

RUNNABLE_TARGETS = {"host", "qemu"}


def _notify(progress: Callable[[str], None] | None, message: str) -> None:
    if progress:
        progress(message)


def resolve_profile(root: Path, target: str) -> Path:
    """Accept a profile name, profile directory, or system.yml path."""
    candidate = Path(target)
    if candidate.is_file():
        return candidate.resolve()
    if candidate.is_dir():
        system = candidate / "system.yml"
        if system.is_file():
            return system.resolve()
    profile = Path(root) / "profiles" / target / "system.yml"
    if profile.is_file():
        return profile
    raise RuntimeError(f"system profile not found: {target}")


def _collect_contracts(root: Path) -> list[Path]:
    paths: list[Path] = []
    for directory in spec.component_dirs(root):
        paths.append(directory / "component.yml")
    for pattern in (
        "system/families/*/family.yml",
        "system/platforms/*/platform.yml",
        "system/shared/abi/*.yml",
        "system/shared/drivers/*.yml",
        "system/shared/drivers/*/*.yml",
        "system/shared/bindings/*.yml",
        "system/shared/libs/*/*.yml",
        "toolchains/*/toolchain.yml",
        "profiles/*/system.yml",
    ):
        paths.extend(sorted(root.glob(pattern)))
    return paths


def _binding_interfaces(root: Path) -> list[str]:
    interfaces: set[str] = set()
    for path in sorted((root / "system" / "shared" / "bindings").glob("*.yml")):
        try:
            doc = util.load_yaml(path)
        except Exception:
            continue
        if (
            isinstance(doc, dict)
            and doc.get("kind") == "Binding"
            and doc.get("interface")
        ):
            interfaces.add(str(doc["interface"]))
    return sorted(interfaces)


def validate_all(root: Path) -> list[dict]:
    root = Path(root)
    results = []
    for path in _collect_contracts(root):
        item = {"path": str(path.relative_to(root))}
        try:
            doc = spec.validate_file(root, path)
            item.update({"ok": True, "kind": doc.get("kind")})
        except Exception as exc:
            item.update({"ok": False, "error": str(exc)})
        results.append(item)

    # Source-level interface conformance for interfaces that declare a binding
    # spec.  A standard with no active provider is recorded as skipped.
    for interface_id in _binding_interfaces(root):
        item = {
            "path": f"verify-interface:{interface_id}",
            "kind": "InterfaceConformance",
            "interface": interface_id,
        }
        result = interface_verifier.verify_interface(root, interface_id)
        if result.get("ok"):
            item.update(
                {
                    "ok": True,
                    "summary": result.get("data", {}).get("summary", ""),
                }
            )
        else:
            error = result.get("error") or {}
            message = str(error.get("message") or "")
            if (
                error.get("code") == "OA_NOT_FOUND"
                and "no active component provides" in message
            ):
                item.update(
                    {
                        "ok": True,
                        "skipped": "no active component provides",
                    }
                )
            else:
                item.update({"ok": False, "error": message})
        results.append(item)
    return results


def _artifact(build: dict) -> tuple[str, Path] | None:
    sim_dir = build.get("sim_dir")
    if sim_dir:
        return "sim", Path(sim_dir)
    image_dir = build.get("image_dir")
    if image_dir:
        return "image", Path(image_dir)
    return None


def _verify_artifact(kind: str, path: Path) -> dict:
    if kind == "sim":
        return system_verifier.verify_system(path)
    return image_verifier.verify_image(path)


def _run_wasm_web_interactive(
    root: Path,
    name: str,
    version: str,
    system_path: Path,
    target: str,
    web_dir: Path,
    checks: list[dict],
    stages: dict,
    progress: Callable[[str], None] | None,
) -> dict:
    import functools
    import http.server
    import os
    import socketserver
    import webbrowser

    class Handler(http.server.SimpleHTTPRequestHandler):
        def log_message(self, format: str, *args) -> None:
            return

    handler = functools.partial(Handler, directory=str(web_dir))
    port = int(os.environ.get("OSA_WEB_PORT") or "0")
    try:
        httpd = socketserver.ThreadingTCPServer(("127.0.0.1", port), handler)
    except OSError as exc:
        message = f"cannot start web preview server: {exc}"
        checks.append({"id": "interactive", "ok": False, "message": message})
        return _result(
            name,
            system_path,
            target,
            checks,
            stages,
            {
                "code": "OA_RUN_FAILED",
                "message": message,
                "fix": "set OSA_WEB_PORT to a free port",
            },
        )
    httpd.allow_reuse_address = True
    url = f"http://127.0.0.1:{httpd.server_address[1]}/index.html"
    _notify(progress, f"[osa] 启动 Web 运行时：{url}（Ctrl+C 停止）")
    if not os.environ.get("OSA_NO_BROWSER"):
        try:
            webbrowser.open(url)
        except Exception:
            pass
    summary = f"web runtime served at {url}"
    run_result = {
        "ok": True,
        "data": {
            "summary": summary,
            "url": url,
            "web_dir": str(web_dir),
            "entry": str(web_dir / "index.html"),
        },
        "error": None,
    }
    stages["interactive"] = run_result
    checks.append(
        {
            "id": "interactive",
            "ok": True,
            "message": summary,
            "artifact": str(web_dir),
            "url": url,
        }
    )
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
    return _result(name, system_path, target, checks, stages, None)


def run_profile(
    root: Path,
    system_path: Path,
    do_build: bool = True,
    do_verify: bool = True,
    interactive: bool = False,
    run_config: str | None = None,
    display_override: str | None = None,
    serial_override: str | None = None,
    qemu_args: tuple[str, ...] | list[str] = (),
    progress: Callable[[str], None] | None = None,
    build_progress: Callable[[int, str], None] | None = None,
    screenshot: bool = False,
    jobs: int | None = None,
    build_overrides: dict | None = None,
) -> dict:
    system_path = Path(system_path)
    system = util.load_yaml(system_path)
    name = (system.get("metadata") or {}).get("name") or system_path.parent.name
    version = (system.get("metadata") or {}).get("version") or "0.0.0"
    target = system.get("target")

    _notify(progress, f"[osa] 正在生成 OS：{name} ({target}) ...")
    _notify(
        progress,
        "[osa] 解析 profile" + ("、构建组件" if do_build else "") + " ...",
    )
    compose_result = compose_mod.compose(
        root,
        system_path,
        None,
        do_build=do_build,
        implementation="default",
        progress=build_progress,
        jobs=jobs,
        build_overrides=build_overrides,
    )
    stages: dict[str, dict] = {"compose": compose_result}
    checks = [
        {
            "id": "compose",
            "ok": bool(compose_result.get("ok")),
            "message": (compose_result.get("data") or {}).get("summary")
            or (compose_result.get("error") or {}).get("message", ""),
        }
    ]
    if not compose_result.get("ok"):
        _notify(progress, "[osa] 生成失败")
        return _result(
            name,
            system_path,
            target,
            checks,
            stages,
            compose_result.get("error"),
        )

    build_info = (compose_result.get("data") or {}).get("build") or {}
    if do_build and isinstance(build_info, dict):
        built = build_info.get("built")
        if build_info.get("cached"):
            _notify(progress, "[osa] 源码未变化，跳过构建（缓存命中）")
        elif isinstance(built, int):
            _notify(progress, f"[osa] 构建完成：{built} 个组件")
        artifact_dir = build_info.get("image_dir") or build_info.get("sim_dir")
        if artifact_dir:
            _notify(progress, f"[osa] 产物：{artifact_dir}")

    if interactive and target == "metal":
        message = f"interactive QEMU is not available for metal system {name}"
        checks.append({"id": "interactive", "ok": False, "message": message})
        return _result(
            name,
            system_path,
            target,
            checks,
            stages,
            {
                "code": "OA_INVALID",
                "message": message,
                "fix": "build with `osa compose <system.yml> --build`, then load the image on the board",
            },
        )

    if target == "metal" and do_build and do_verify:
        build = (compose_result.get("data") or {}).get("build") or {}
        artifact = _artifact(build) if isinstance(build, dict) else None
        if artifact is None:
            message = "metal build produced no image artifact"
            checks.append({"id": "verify", "ok": False, "message": message})
            return _result(
                name,
                system_path,
                target,
                checks,
                stages,
                {
                    "code": "OA_BUILD_FAILED",
                    "message": message,
                    "fix": "inspect data.stages.compose.data.build",
                },
            )
        checks.append(
            {
                "id": "manual",
                "ok": True,
                "message": "metal image built; load it on the board and check the expected serial output",
                "artifact": str(artifact[1]),
                "expect": (system.get("verify") or {}).get("expect") or [],
            }
        )
        if screenshot:
            checks.append(
                {
                    "id": "screenshot",
                    "ok": True,
                    "message": "skipped: metal image has no host runtime log",
                }
            )
        _notify(progress, "[osa] metal 镜像已生成；请按 LOAD.txt 在真机上验证")
        return _result(name, system_path, target, checks, stages, None)

    if interactive:
        build = (compose_result.get("data") or {}).get("build") or {}
        artifact = _artifact(build) if isinstance(build, dict) else None
        if artifact is None:
            image_dir = root / "out" / name / version / str(target) / "image"
            if (image_dir / "manifest.yml").is_file():
                artifact = ("image", image_dir)
        if artifact is None:
            message = (
                "interactive run needs a built image; "
                f"no artifact found for {name}@{version} ({target})"
            )
            checks.append({"id": "interactive", "ok": False, "message": message})
            return _result(
                name,
                system_path,
                target,
                checks,
                stages,
                {
                    "code": "OA_NOT_BUILT",
                    "message": message,
                    "fix": "drop --no-build, or run `osa compose <system.yml> --build` first",
                },
            )
        kind, path = artifact
        if kind == "sim" and target == "host":
            manifest_path = path / "manifest.yml"
            manifest = util.load_yaml(manifest_path) if manifest_path.is_file() else {}
            launcher = manifest.get("launcher") or {}
            if launcher.get("kind") == "wasm-web":
                return _run_wasm_web_interactive(
                    root,
                    name,
                    version,
                    system_path,
                    target,
                    path,
                    checks,
                    stages,
                    progress,
                )
            binary_name = launcher.get("binary")
            if not binary_name:
                entries = manifest.get("components") or {}
                for entry in entries.values():
                    if entry.get("binary"):
                        binary_name = entry.get("binary")
                        break
            binary = path / str(binary_name) if binary_name else None
            if binary is None or not binary.is_file():
                message = f"interactive run found no host simulator binary under {path}"
                checks.append({"id": "interactive", "ok": False, "message": message})
                return _result(
                    name,
                    system_path,
                    target,
                    checks,
                    stages,
                    {
                        "code": "OA_NOT_BUILT",
                        "message": message,
                        "fix": "build the host sim system first",
                    },
                )
            _notify(progress, f"[osa] 启动 host 模拟 OS：{binary.name}（exit/EOF 退出）")
            proc = subprocess.run(
                [str(binary)],
                cwd=path,
                env=builder.build_env(path),
            )
            run_result = {
                "ok": proc.returncode == 0,
                "data": {
                    "summary": f"host sim exited with code {proc.returncode}",
                    "binary": str(binary),
                },
                "error": None
                if proc.returncode == 0
                else {
                    "code": "OA_RUN_FAILED",
                    "message": f"host sim exited with code {proc.returncode}",
                },
            }
            stages["interactive"] = run_result
            run_data = run_result.get("data") or {}
            checks.append(
                {
                    "id": "interactive",
                    "ok": bool(run_result.get("ok")),
                    "message": run_data.get("summary", ""),
                    "artifact": str(binary),
                }
            )
            if not run_result.get("ok"):
                return _result(
                    name,
                    system_path,
                    target,
                    checks,
                    stages,
                    run_result.get("error"),
                )
            return _result(name, system_path, target, checks, stages, None)
        if kind != "image":
            message = f"interactive run currently supports image systems only; {name} built a {kind} bundle"
            checks.append({"id": "interactive", "ok": False, "message": message})
            return _result(
                name,
                system_path,
                target,
                checks,
                stages,
                {
                    "code": "OA_INVALID",
                    "message": message,
                    "fix": "use the sim bundle launcher for host systems",
                },
            )
        _notify(progress, "[osa] 把 QEMU 交给当前终端；退出用 Ctrl-A x")
        run_result = image_verifier.run_interactive(
            path,
            run_config=run_config,
            display=display_override,
            serial=serial_override,
            qemu_args=tuple(qemu_args or ()),
        )
        stages["interactive"] = run_result
        run_data = run_result.get("data") or {}
        checks.append(
            {
                "id": "interactive",
                "ok": bool(run_result.get("ok")),
                "message": run_data.get("summary")
                or (run_result.get("error") or {}).get("message", ""),
                "artifact": str(path),
            }
        )
        if not run_result.get("ok"):
            return _result(
                name,
                system_path,
                target,
                checks,
                stages,
                run_result.get("error"),
            )
        return _result(name, system_path, target, checks, stages, None)

    if do_build and do_verify:
        build = (compose_result.get("data") or {}).get("build") or {}
        artifact = _artifact(build)
        if artifact is None:
            checks.append(
                {
                    "id": "verify",
                    "ok": False,
                    "message": "build produced no sim/image artifact",
                }
            )
            return _result(
                name,
                system_path,
                target,
                checks,
                stages,
                {
                    "code": "OA_TEST_REQUIRED",
                    "message": "build produced no sim/image artifact",
                    "fix": "check the family build adapter",
                },
            )
        kind, path = artifact
        what = "QEMU" if kind == "image" else "sim"
        expect = (system.get("verify") or {}).get("expect") or []
        if kind == "image" and expect:
            _notify(progress, f"[osa] 启动 {what} 验证（{len(expect)} 条断言）...")
        else:
            _notify(progress, f"[osa] 启动 {what} 验证 ...")
        verify_result = _verify_artifact(kind, path)
        stages["verify"] = verify_result
        verify_data = verify_result.get("data") or {}
        summary = verify_data.get("summary") or "验证完成"
        _notify(progress, f"[osa] {summary}")
        for artifact in verify_data.get("artifacts") or []:
            _notify(
                progress,
                f"[osa] 无头产物已导出：{artifact.get('output')} "
                f"({artifact.get('bytes', 0)} bytes, guest {artifact.get('path')})",
            )
        checks.append(
            {
                "id": "verify",
                "ok": bool(verify_result.get("ok")),
                "message": verify_data.get("summary")
                or (verify_result.get("error") or {}).get("message", ""),
                "kind": kind,
                "artifact": str(path),
                "suites": verify_data.get("suites") or [],
            }
        )
        if screenshot:
            captured = screenshot_mod.capture_system_preview(
                system_path,
                system,
                verify_data,
                verify_ok=bool(verify_result.get("ok")),
                force=True,
            )
            if captured is not None:
                stages["screenshot"] = {"ok": True, "path": str(captured)}
                checks.append(
                    {
                        "id": "screenshot",
                        "ok": True,
                        "message": f"preview -> {captured}",
                    }
                )
                _notify(progress, f"[osa] 截图已保存：{captured}")
            else:
                message = "screenshot skipped (unsupported system or Pillow not available)"
                stages["screenshot"] = {"ok": False, "message": message}
                checks.append(
                    {"id": "screenshot", "ok": False, "message": message}
                )
        if not verify_result.get("ok"):
            return _result(
                name,
                system_path,
                target,
                checks,
                stages,
                verify_result.get("error"),
            )

    return _result(name, system_path, target, checks, stages, None)


def _result(
    name: str,
    system_path: Path,
    target: str | None,
    checks: list[dict],
    stages: dict,
    error: dict | None,
) -> dict:
    ok = all(check.get("ok") for check in checks)
    summary = "; ".join(f"{c['id']}: {'ok' if c['ok'] else 'fail'}" for c in checks)
    data = {
        "summary": f"run {name}: {summary}",
        "system": name,
        "profile": str(system_path),
        "target": target,
        "ok": ok,
        "checks": checks,
        "stages": stages,
    }
    if ok:
        return util.envelope(True, "run", data=data)
    return util.envelope(
        False,
        "run",
        data=data,
        error=error
        or {
            "code": "OA_RUN_FAILED",
            "message": summary,
            "fix": "inspect data.checks and data.stages",
        },
    )


def run_all(
    root: Path,
    do_build: bool = True,
    do_verify: bool = True,
    progress: Callable[[str], None] | None = None,
    build_progress: Callable[[int, str], None] | None = None,
    screenshot: bool = False,
    jobs: int | None = None,
    build_overrides: dict | None = None,
) -> dict:
    _notify(progress, "[osa] 全仓库回归：校验契约并运行所有 host/qemu profile ...")
    validation = validate_all(root)
    failed_contracts = [item for item in validation if not item["ok"]]
    profiles = sorted(root.glob("profiles/*/system.yml"))
    _notify(
        progress,
        f"[osa] 契约：{len(validation) - len(failed_contracts)}/{len(validation)}，"
        f"profile：{len(profiles)}",
    )

    results = []
    for profile in profiles:
        system = util.load_yaml(profile)
        target = system.get("target")
        if target not in RUNNABLE_TARGETS:
            name = (system.get("metadata") or {}).get("name") or profile.parent.name
            _notify(progress, f"[osa] 跳过 {name} (target {target})")
            results.append(
                {
                    "system": name,
                    "profile": str(profile),
                    "target": target,
                    "ok": True,
                    "skipped": f"target {target} is not runnable on this host",
                }
            )
            continue
        result = run_profile(
            root,
            profile,
            do_build=do_build,
            do_verify=do_verify,
            progress=progress,
            build_progress=build_progress,
            screenshot=screenshot,
            jobs=jobs,
            build_overrides=build_overrides,
        )
        results.append(
            {
                "system": result.get("data", {}).get("system"),
                "profile": str(profile),
                "target": target,
                "ok": bool(result.get("ok")),
                "summary": result.get("data", {}).get("summary"),
                "checks": result.get("data", {}).get("checks") or [],
                "error": result.get("error"),
            }
        )

    ok = not failed_contracts and all(item.get("ok") for item in results)
    ran = sum(1 for item in results if not item.get("skipped"))
    data = {
        "summary": (
            f"run --all: {len(validation) - len(failed_contracts)}/{len(validation)} contracts, "
            f"{sum(1 for item in results if item.get('ok') and not item.get('skipped'))}/{ran} systems"
        ),
        "ok": ok,
        "contracts": validation,
        "systems": results,
    }
    _notify(progress, f"[osa] {data['summary']}")
    if ok:
        return util.envelope(True, "run", data=data)
    return util.envelope(
        False,
        "run",
        data=data,
        error={
            "code": "OA_RUN_FAILED",
            "message": data["summary"],
            "fix": "inspect data.contracts and data.systems",
        },
    )
