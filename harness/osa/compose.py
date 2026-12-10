from __future__ import annotations

from pathlib import Path

from . import spec, system_builder, util


def _split_ref(ref: str):
    if "@" in ref:
        name, version = ref.split("@", 1)
    else:
        name, version = ref, None
    # 支持 `sched`、`components/sched`、`components/core/sched` 三种写法。
    name = name.rstrip("/").rsplit("/", 1)[-1]
    return name, version


def compose(
    root: Path,
    system_path: Path,
    toolchain_override: str | None = None,
    do_build: bool = False,
    implementation: str = "default",
) -> dict:
    root = Path(root)
    system_path = Path(system_path)

    if not system_path.exists():
        return util.fail("compose", "OA_NOT_FOUND", f"system file not found: {system_path}")

    system = spec.load_system(system_path)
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

    providers: dict[str, str] = {}
    resolved = {}
    plan_components = {}

    for key, ref in (system.get("components") or {}).items():
        component_id, component_version = _split_ref(ref)
        try:
            component = spec.load_component(root, component_id)
        except Exception as exc:
            return util.fail("compose", "OA_NOT_FOUND", str(exc))

        if component_version and component["version"] != component_version:
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"component version mismatch: {component_id}@{component_version}, "
                f"available {component['version']}",
            )

        if toolchain["language"] != component["language"]:
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"language mismatch: toolchain {toolchain_id}={toolchain['language']}, "
                f"component {component_id}={component['language']}",
            )

        if component.get("toolchains") and toolchain_id not in component["toolchains"]:
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"component {component_id} does not support toolchain {toolchain_id}",
                f"supported: {', '.join(component['toolchains'])}",
            )

        if target not in (component.get("targets") or []):
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"component {component_id} does not support target {target}",
                f"supported: {', '.join(component.get('targets') or [])}",
            )

        for provided in component.get("provides") or []:
            if provided not in interface_slots:
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"component {component_id} provides {provided}, "
                    f"which family {family_id} does not define",
                )
            if provided in providers:
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"interface {provided} has two providers: "
                    f"{providers[provided]} and {component_id}",
                    "v0.1 allows exactly one provider per interface",
                )
            providers[provided] = component_id

        implementations = component.get("implementations") or {}
        impl_name = "default" if "default" in implementations else next(iter(implementations), None)
        impl = implementations.get(impl_name) if impl_name else {}

        resolved[key] = {
            "component": component_id,
            "version": component["version"],
            "implementation": impl_name,
        }
        component_path = spec.component_dir(root, component_id).relative_to(root).as_posix()
        plan_components[key] = {
            "source": component_path,
            "version": component["version"],
            "provides": component.get("provides") or [],
            "requires": component.get("requires") or [],
            "implementation": impl_name,
            "path": (impl or {}).get("source"),
        }
        checks.append({"check": f"{key}.provides", "ok": True})

    missing = []
    for key, comp in plan_components.items():
        for req in comp["requires"]:
            if req not in providers:
                missing.append(f"{key} requires {req}")
    if missing:
        return util.fail(
            "compose",
            "OA_CONFLICT",
            "unresolved interface requirements: " + "; ".join(missing),
            "add a component that provides the missing interface",
        )

    out_dir = root / "out" / name / version / target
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
        "drivers": drivers,
        "interfaces": {iface["id"]: iface["version"] for iface in interface_docs.values()},
        "resolved": resolved,
    }
    plan = {
        "apiVersion": "osa/v0",
        "kind": "ComposePlan",
        "system": name,
        "version": version,
        "target": target,
        "family": f"{family_id}@{family['version']}",
        "toolchain": f"{toolchain_id}@{toolchain['version']}",
        "platform": platform,
        "drivers": drivers,
        "components": plan_components,
        "interfaces": plan_interfaces,
        "checks": checks,
        "build": "sim-bundle",
    }

    lock_path = out_dir / "system.lock.yml"
    plan_path = out_dir / "plan.yml"
    util.save_yaml(lock_path, lock)
    util.save_yaml(plan_path, plan)

    build_result = None
    if do_build:
        build_result = system_builder.build_system(
            root,
            family,
            system,
            plan,
            toolchain,
            out_dir,
            implementation_name=implementation,
        )

    summary = (
        f"composed {name}@{version} for {target} with {family_id}/{toolchain_id}; "
        f"plan written to {plan_path}"
    )
    if build_result is not None:
        artifact_dir = build_result.get("sim_dir") or build_result.get("image_dir")
        if artifact_dir:
            summary += (
                f"; built {build_result['built']} component(s) [{implementation}], "
                f"skipped {build_result['skipped']} -> {artifact_dir}"
            )
        else:
            summary += "; build adapter failed"

    data = {
        "summary": summary,
        "plan": plan,
        "lock": lock,
        "plan_path": str(plan_path),
        "lock_path": str(lock_path),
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
