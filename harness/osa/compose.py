from __future__ import annotations

from pathlib import Path

from . import spec, util


def _split_ref(ref: str):
    if "@" in ref:
        name, version = ref.split("@", 1)
    else:
        name, version = ref, None
    if name.startswith("seeds/"):
        name = name[len("seeds/"):]
    return name, version


def compose(root: Path, system_path: Path, toolchain_override: str | None = None) -> dict:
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

    interface_slots = set((family.get("interfaces") or {}).values())
    interface_docs = {}
    checks = []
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
        seed_id, seed_version = _split_ref(ref)
        try:
            seed = spec.load_seed(root, seed_id)
        except Exception as exc:
            return util.fail("compose", "OA_NOT_FOUND", str(exc))

        if seed_version and seed["version"] != seed_version:
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"seed version mismatch: {seed_id}@{seed_version}, available {seed['version']}",
            )

        if toolchain["language"] != seed["language"]:
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"language mismatch: toolchain {toolchain_id}={toolchain['language']}, "
                f"seed {seed_id}={seed['language']}",
            )

        if seed.get("toolchains") and toolchain_id not in seed["toolchains"]:
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"seed {seed_id} does not support toolchain {toolchain_id}",
                f"supported: {', '.join(seed['toolchains'])}",
            )

        if target not in (seed.get("targets") or []):
            return util.fail(
                "compose",
                "OA_CONFLICT",
                f"seed {seed_id} does not support target {target}",
                f"supported: {', '.join(seed.get('targets') or [])}",
            )

        for provided in seed.get("provides") or []:
            if provided not in interface_slots:
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"seed {seed_id} provides {provided}, which family {family_id} does not define",
                )
            if provided in providers:
                return util.fail(
                    "compose",
                    "OA_CONFLICT",
                    f"interface {provided} has two providers: {providers[provided]} and {seed_id}",
                    "v0.1 allows exactly one provider per interface",
                )
            providers[provided] = seed_id

        resolved[key] = {"seed": seed_id, "version": seed["version"]}
        plan_components[key] = {
            "source": f"seeds/{seed_id}",
            "version": seed["version"],
            "provides": seed.get("provides") or [],
            "requires": seed.get("requires") or [],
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
            "add a seed that provides the missing interface",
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
        "components": plan_components,
        "interfaces": plan_interfaces,
        "checks": checks,
        "build": "not-implemented-in-v0.1",
    }

    lock_path = out_dir / "system.lock.yml"
    plan_path = out_dir / "plan.yml"
    util.save_yaml(lock_path, lock)
    util.save_yaml(plan_path, plan)

    return util.envelope(
        True,
        "compose",
        data={
            "summary": (
                f"composed {name}@{version} for {target} with {family_id}/{toolchain_id}; "
                f"plan written to {plan_path}"
            ),
            "plan": plan,
            "lock": lock,
            "plan_path": str(plan_path),
            "lock_path": str(lock_path),
            "build": "not-implemented-in-v0.1",
        },
        next=None,
    )
