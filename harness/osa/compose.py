# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

from . import assembly, binding_plan, builder, spec, system_builder, util


def _run_prebuild(
    root: Path,
    out_dir: Path,
    plan: dict,
    progress: Callable[[int, str], None] | None = None,
    user_libs: list[str] | None = None,
) -> list[str]:
    instances = (plan.get("assembly") or {}).get("instances") or {}
    commands: list[tuple[str, str | list[str]]] = []
    seen: set[str] = set()
    component_ids: list[str] = []
    for name in sorted(instances):
        component_id = instances[name].get("component_id")
        if component_id:
            component_ids.append(str(component_id))
    for lib_id in user_libs or []:
        component_ids.append(str(lib_id).split("@", 1)[0])
    try:
        for component_id in component_ids:
            if component_id in seen:
                continue
            seen.add(component_id)
            component = spec.load_component(root, component_id)
            for entry in component.get("prebuild") or []:
                if isinstance(entry, str) and entry.strip():
                    commands.append((str(component_id), entry))
                elif (
                    isinstance(entry, list)
                    and entry
                    and all(isinstance(item, str) and item for item in entry)
                ):
                    commands.append((str(component_id), list(entry)))
                else:
                    raise RuntimeError(
                        f"component {component_id} has invalid prebuild entry: {entry!r}"
                    )
    except Exception as exc:
        return [str(exc)]

    if not commands:
        return []

    env = builder.build_env(root)
    replacements = {
        "{python}": sys.executable,
        "{root}": str(root),
    }

    def expand(value: str) -> str:
        for key, replacement in replacements.items():
            value = value.replace(key, replacement)
        return value

    log_path = out_dir / "build" / "prebuild.log"
    log_path.parent.mkdir(parents=True, exist_ok=True)
    errors: list[str] = []
    with log_path.open("a", encoding="utf-8") as log:
        for component_id, entry in commands:
            if progress:
                progress(0, f"预构建 {component_id}")
            if isinstance(entry, str):
                command: str | list[str] = expand(entry)
                shell = True
                display = command
            else:
                command = [expand(item) for item in entry]
                shell = False
                display = " ".join(command)
            log.write(f"\n$ {display}\n")
            log.flush()
            try:
                proc = subprocess.run(
                    command,
                    cwd=root,
                    env=env,
                    shell=shell,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                )
            except OSError as exc:
                errors.append(f"prebuild failed for {component_id}: {exc}")
                break
            if proc.stdout:
                log.write(proc.stdout)
                log.flush()
            if proc.returncode != 0:
                tail = (proc.stdout or "")[-2000:]
                detail = f": {tail.strip()}" if tail.strip() else ""
                errors.append(
                    f"prebuild failed for {component_id} ({proc.returncode}): "
                    f"{display} (log: {log_path}){detail}"
                )
                break
    return errors


def _split_ref(ref: str):
    if "@" in ref:
        name, version = ref.split("@", 1)
    else:
        name, version = ref, None
    # 规范写法是组件 id（`sched`）或 category/id（`services/vfs`）；
    # 兼容旧的 `components/...` 路径写法。
    name = name.rstrip("/")
    if name.startswith("components/"):
        parts = name.split("/")
        name = "/".join(parts[-2:]) if len(parts) >= 3 else parts[-1]
    return name, version


def _check_test_policy(
    root: Path,
    system: dict,
    plan_components: dict,
    family_kind: str | None = None,
) -> dict | None:
    verify = system.get("verify") or {}
    kind = verify.get("kind")
    if kind not in ("sim", "image"):
        return util.fail(
            "compose",
            "OA_TEST_REQUIRED",
            f"system {system.get('metadata', {}).get('name')} has no verify.kind",
            "add verify: { kind: sim } or verify: { kind: image, expect: [...] }",
        )
    if kind == "image" and not verify.get("expect"):
        return util.fail(
            "compose",
            "OA_TEST_REQUIRED",
            "image system verify.expect is empty",
            "add expected serial output patterns",
        )

    teachable = 0
    for slot, info in plan_components.items():
        component_id = spec.component_id_from_source(info["source"])
        try:
            component = spec.load_component(root, component_id)
        except Exception as exc:
            return util.fail("compose", "OA_TEST_REQUIRED", str(exc))
        teaching_verify = (component.get("teaching") or {}).get("verify") or {}
        if teaching_verify.get("suites"):
            teachable += 1

    if kind == "sim" and teachable == 0:
        if family_kind == "wasm-bundle" and verify.get("expect"):
            return None
        return util.fail(
            "compose",
            "OA_TEST_REQUIRED",
            "sim system selects no component with teaching.verify",
            "add a teachable component or use an image system",
        )
    return None


def compose(
    root: Path,
    system_path: Path,
    toolchain_override: str | None = None,
    do_build: bool = False,
    implementation: str = "default",
    persist: bool = True,
    progress: Callable[[int, str], None] | None = None,
    jobs: int | None = None,
    build_overrides: dict | None = None,
) -> dict:
    root = Path(root)
    system_path = Path(system_path)
    if do_build and not persist:
        raise RuntimeError("compose: build requires persist=True")

    if not system_path.exists():
        return util.fail("compose", "OA_NOT_FOUND", f"system file not found: {system_path}")

    system = spec.load_system(system_path)
    if build_overrides:
        build_cfg = dict(system.get("build") or {})
        if build_overrides.get("opt_level") is not None:
            build_cfg["opt_level"] = build_overrides["opt_level"]
        extra_cflags = build_overrides.get("cflags") or []
        if extra_cflags:
            build_cfg["cflags"] = list(build_cfg.get("cflags") or []) + [
                str(flag) for flag in extra_cflags
            ]
        system["build"] = build_cfg
    try:
        spec.validate_doc(root, system)
    except Exception as exc:
        return util.fail("compose", "OA_INVALID", str(exc))

    name = system["metadata"]["name"]
    version = system["metadata"]["version"]
    target = system["target"]

    family_ref = system["family"]
    family_id, family_version = _split_ref(family_ref)
    try:
        family = spec.load_family(root, family_id)
    except Exception as exc:
        return util.fail("compose", "OA_NOT_FOUND", str(exc))

    if family_version and not family["version"].startswith(family_version):
        return util.fail(
            "compose",
            "OA_CONFLICT",
            f"family version mismatch: requested {family_ref}, available {family['version']}",
        )

    toolchain_id = toolchain_override or system.get("toolchain")
    if not toolchain_id:
        accepted = family.get("toolchains") or []
        if not accepted:
            return util.fail("compose", "OA_CONFLICT", f"family {family_id} declares no toolchains")
        toolchain_id = accepted[0]

    try:
        toolchain = spec.load_toolchain(root, toolchain_id)
    except Exception as exc:
        return util.fail("compose", "OA_NOT_FOUND", str(exc))

    if toolchain_id not in (family.get("toolchains") or []):
        return util.fail(
            "compose",
            "OA_CONFLICT",
            f"family {family_id} does not accept toolchain {toolchain_id}",
            f"accepted: {', '.join(family.get('toolchains') or [])}",
        )

    if target not in (family.get("targets") or []):
        return util.fail(
            "compose",
            "OA_CONFLICT",
            f"family {family_id} does not support target {target}",
            f"supported: {', '.join(family.get('targets') or [])}",
        )

    family_build_cfg = family.get("build") or {}
    profile_build_cfg = system.get("build") or {}
    user_backend = str(
        profile_build_cfg.get("user_backend")
        or spec.resolve_user_backend(family)
    )
    allowed = {
        "firmware-image": {"ipc", "syscall"},
        "boot-image": {"direct", "ipc"},
        "sim-bundle": {"host", "none"},
        "cluster-bundle": {"rpc"},
        "wasm-bundle": {"wasm"},
        "vm-image": {"none"},
    }
    kind = family_build_cfg.get("kind")
    if user_backend not in allowed.get(kind, set()):
        return util.fail(
            "compose",
            "OA_CONFLICT",
            f"family {family_id} build.kind={kind} cannot use "
            f"user_backend={user_backend}",
            f"allowed: {', '.join(sorted(allowed.get(kind, set()))) or '-'}",
        )

    checks = []
    platform = None
    drivers = {}

    if system.get("platform"):
        try:
            platform = spec.load_platform(root, system["platform"])
        except Exception as exc:
            return util.fail("compose", "OA_NOT_FOUND", str(exc))

        boot_ref = (family.get("build") or {}).get("boot") or family.get("boot")
        if boot_ref:
            boot_id = boot_ref.split("@", 1)[0]
            if platform.get("boot") and platform["boot"] != boot_id:
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"platform {platform['id']} needs boot={platform['boot']}, "
                    f"family uses boot={boot_id}",
                )
        elif platform.get("boot"):
            boot_id = platform["boot"]
            try:
                boot = spec.load_component(root, boot_id)
            except Exception as exc:
                return util.fail("compose", "OA_NOT_FOUND", str(exc))
            if boot.get("role") != "boot":
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"component {boot_id} has role={boot.get('role')}, expected boot",
                )
            topology = (family.get("build") or {}).get("topology")
            if topology and topology not in (boot.get("topologies") or []):
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"boot component {boot_id} does not support topology={topology}",
                )

        for device in platform.get("devices") or []:
            driver_id = device.get("driver")
            if not driver_id:
                continue
            try:
                driver = spec.load_component(root, driver_id)
            except Exception as exc:
                return util.fail("compose", "OA_NOT_FOUND", str(exc))
            if driver.get("role") != "driver":
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"component {driver_id} has role={driver.get('role')}, expected driver",
                )
            if device["match"] not in (driver.get("matches") or []):
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"driver {driver_id} does not match {device['match']}",
                    f"matches: {', '.join(driver.get('matches') or [])}",
                )
            drivers[driver_id] = {
                "match": device["match"],
                "protocol": driver.get("protocol"),
                "provides": driver.get("provides") or [],
            }
            checks.append(
                {"check": f"driver.{driver_id}", "ok": True, "match": device["match"]}
            )

    interface_slots = set((family.get("interfaces") or {}).values())
    interface_docs = {}
    for slot, iface_id in (family.get("interfaces") or {}).items():
        try:
            iface = spec.load_interface(root, iface_id)
        except Exception as exc:
            return util.fail("compose", "OA_NOT_FOUND", str(exc))
        interface_docs[slot] = iface
        checks.append(
            {
                "check": f"interface.{slot}",
                "ok": True,
                "id": iface_id,
                "version": iface["version"],
            }
        )

    try:
        assembly_plan = assembly.resolve(
            root,
            system,
            family,
            toolchain=toolchain,
            toolchain_id=toolchain_id,
            target=target,
            interface_slots=interface_slots,
            platform=platform,
        )
    except assembly.AssemblyError as exc:
        return util.fail(
            "compose",
            "OA_CONFLICT",
            str(exc),
            "check assembly domains/instances/links and component/interface contracts",
        )

    try:
        binding_plan.collect_layout(root, assembly_plan)
    except binding_plan.BindingPlanError as exc:
        return util.fail(
            "compose",
            "OA_INVALID",
            str(exc),
            "check assembly app endpoints/grants/startup and mount configs",
        )

    providers: dict[str, str] = {}
    resolved = {}
    plan_components = {}
    for instance_name, instance in assembly_plan["instances"].items():
        for provided in instance["interfaces"]:
            providers.setdefault(provided, instance["component_id"])
        domain_kind = assembly_plan["domains"][instance["domain"]]["kind"]
        resolved[instance_name] = {
            "component": instance["component_id"],
            "version": instance["version"],
            "implementation": instance["implementation"],
        }
        if domain_kind in ("kernel", "host"):
            plan_components[instance_name] = {
                "source": instance["source"],
                "version": instance["version"],
                "provides": instance["interfaces"],
                "requires": instance["requires"],
                "implementation": instance["implementation"],
                "path": instance["path"],
            }
        checks.append({"check": f"{instance_name}.provides", "ok": True})
    checks.append(
        {
            "check": "assembly.links",
            "ok": True,
            "count": len(assembly_plan["links"]),
        }
    )

    test_error = _check_test_policy(
        root, system, plan_components, family_kind=kind
    )
    if test_error is not None:
        return test_error

    out_dir = root / "out" / name / version / target
    if persist:
        out_dir.mkdir(parents=True, exist_ok=True)

    plan_interfaces = {}
    for slot, iface in interface_docs.items():
        plan_interfaces[slot] = {
            "id": iface["id"],
            "version": iface["version"],
            "status": iface["status"],
            "methods": [m["name"] for m in iface.get("methods", [])],
            "provider": providers.get(iface["id"]),
        }

    lock = {
        "apiVersion": "osa/v0",
        "system": name,
        "version": version,
        "target": target,
        "family": f"{family_id}@{family['version']}",
        "toolchain": f"{toolchain_id}@{toolchain['version']}",
        "platform": platform["id"] if platform else None,
        "run": system.get("run"),
        "drivers": drivers,
        "interfaces": {iface["id"]: iface["version"] for iface in interface_docs.values()},
        "resolved": resolved,
        "assembly": assembly_plan,
    }
    family_build = dict(family.get("build") or {})
    if platform and platform.get("boot") and not family_build.get("boot"):
        family_build["boot"] = platform["boot"]
    plan = {
        "apiVersion": "osa/v0",
        "kind": "ComposePlan",
        "system": name,
        "version": version,
        "target": target,
        "family": f"{family_id}@{family['version']}",
        "toolchain": f"{toolchain_id}@{toolchain['version']}",
        "family_build": {
            **{
                key: family_build[key]
                for key in ("kind", "boot", "runtime", "user_libs",
                            "topology", "binding", "delivery")
                if family_build.get(key)
            },
            "user_backend": user_backend,
        },
        "platform": platform,
        "run": system.get("run"),
        "drivers": drivers,
        "components": plan_components,
        "interfaces": plan_interfaces,
        "assembly": assembly_plan,
        "checks": checks,
        "build": family_build.get("kind") or "unknown",
    }

    lock_path = out_dir / "system.lock.yml"
    plan_path = out_dir / "plan.yml"
    if persist:
        util.save_yaml(lock_path, lock)
        util.save_yaml(plan_path, plan)

    build_result = None
    if do_build:
        cached_build = system_builder.cached_build_system(
            root,
            family,
            system,
            plan,
            toolchain,
            out_dir,
            implementation_name=implementation,
        )
        if cached_build is not None:
            if progress:
                progress(100, "缓存命中")
            build_result = cached_build
        else:
            effective_build = dict(family.get("build") or {})
            effective_build.update(system.get("build") or {})
            prebuild_errors = _run_prebuild(
                root,
                out_dir,
                plan,
                progress,
                user_libs=spec.resolve_user_libs(effective_build),
            )
            if prebuild_errors:
                build_result = {
                    "ok": False,
                    "built": 0,
                    "skipped": 0,
                    "errors": prebuild_errors,
                    "manifest": {},
                    "manifest_path": None,
                    "image_dir": None,
                    "sim_dir": None,
                }
            else:
                build_result = system_builder.build_system(
                    root,
                    family,
                    system,
                    plan,
                    toolchain,
                    out_dir,
                    implementation_name=implementation,
                    progress=progress,
                    jobs=jobs,
                )

    if persist:
        summary = (
            f"composed {name}@{version} for {target} with {family_id}/{toolchain_id}; "
            f"plan written to {plan_path}"
        )
    else:
        summary = (
            f"resolved {name}@{version} for {target} with {family_id}/{toolchain_id}; "
            "nothing written"
        )
    if build_result is not None:
        artifact_dir = build_result.get("sim_dir") or build_result.get("image_dir")
        if artifact_dir:
            summary += (
                f"; built {build_result['built']} component(s) [{implementation}], "
                f"skipped {build_result['skipped']} -> {artifact_dir}"
            )
            if build_result.get("cached"):
                summary += " (cached: sources unchanged)"
        else:
            summary += "; build adapter failed"

    data = {
        "summary": summary,
        "plan": plan,
        "lock": lock,
        "plan_path": str(plan_path) if persist else None,
        "lock_path": str(lock_path) if persist else None,
        "build": build_result if build_result is not None else "plan-only",
    }

    if build_result is not None and not build_result["ok"]:
        return util.envelope(
            False,
            "compose",
            data=data,
            error={
                "code": "OA_BUILD_FAILED",
                "message": "system build failed: " + "; ".join(build_result["errors"]),
                "fix": "inspect data.build.errors; the family adapter decides what to build",
            },
            next=None,
        )

    return util.envelope(True, "compose", data=data, next=None)


def render_plan(plan: dict, system_path: Path) -> str:
    """Human-readable association chain for a resolved profile."""
    lines = [f"{plan['system']}@{plan['version']}  ({system_path})", ""]

    lines.append(f"target     {plan['target']}")
    lines.append(f"family     {plan['family']}")
    lines.append(f"toolchain  {plan['toolchain']}")

    build = plan.get("family_build") or {}
    detail = "  ".join(
        f"{key}={build[key]}"
        for key in ("boot", "runtime", "topology", "binding", "delivery")
        if build.get(key)
    )
    kind = plan.get("build") or "unknown"
    lines.append(f"build      {kind}" + (f"  ({detail})" if detail else ""))

    platform = plan.get("platform")
    if platform:
        flags = [name for name in ("acpi", "dtb") if platform.get(name)]
        flag_text = f"  [{', '.join(flags)}]" if flags else ""
        lines.append(
            f"platform   {platform['id']}  {platform['arch']} / {platform['firmware']} / "
            f"boot={platform['boot']}{flag_text}"
        )
    else:
        lines.append("platform   -")

    run_cfg = plan.get("run") or {}
    if run_cfg:
        run_bits = " ".join(
            f"{key}={run_cfg[key]}"
            for key in ("machine", "cpu", "memory", "kernel", "serial", "display")
            if run_cfg.get(key)
        )
        if isinstance(run_cfg.get("configs"), dict) and run_cfg["configs"]:
            run_bits += " configs=" + ",".join(
                str(name) for name in sorted(run_cfg["configs"])
            )
        lines.append(f"run        {run_bits}")

    lines.append("")
    lines.append("interfaces")
    interfaces = plan.get("interfaces") or {}
    if interfaces:
        for slot, iface in interfaces.items():
            provider = iface.get("provider") or "-"
            lines.append(f"  {slot:10} {iface['id']}@{iface['version']:6} <- {provider}")
    else:
        lines.append("  -")

    lines.append("")
    lines.append("components")
    components = plan.get("components") or {}
    if components:
        for key, comp in components.items():
            provides = ",".join(comp.get("provides") or []) or "-"
            lines.append(
                f"  {key:10} {comp['source']}@{comp['version']:6} "
                f"{comp['implementation']:8} {provides}"
            )
    else:
        lines.append("  -")

    lines.append("")
    lines.append("drivers")
    drivers = plan.get("drivers") or {}
    if drivers:
        for driver_id, info in drivers.items():
            provides = ",".join(info.get("provides") or []) or "-"
            lines.append(
                f"  {driver_id:14} {info.get('match', ''):24} "
                f"{info.get('protocol', ''):8} {provides}"
            )
    else:
        lines.append("  -")

    if platform:
        lines.append("")
        lines.append("devices")
        devices = platform.get("devices") or []
        if devices:
            for device in devices:
                lines.append(
                    f"  {device['match']:24} -> {device.get('driver') or '-'}"
                )
        else:
            lines.append("  -")

    checks = plan.get("checks") or []
    if checks:
        lines.append("")
        lines.append(f"checks     {len(checks)} passed")

    return "\n".join(lines)
