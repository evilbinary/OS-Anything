from __future__ import annotations

from pathlib import Path

from .. import spec


def build(
    root: Path,
    family: dict,
    system: dict,
    plan: dict,
    toolchain: dict,
    out_dir: Path,
    implementation_name: str = "default",
) -> dict:
    boot_ref = (family.get("build") or {}).get("boot") or family.get("boot")
    if not boot_ref:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"family {family.get('id')} has no build.boot"],
            "manifest": {},
            "manifest_path": None,
            "sim_dir": None,
            "launcher": None,
        }

    boot_id = boot_ref.split("@", 1)[0]

    try:
        boot = spec.load_component(Path(root), boot_id)
    except Exception as exc:
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [str(exc)],
            "manifest": {},
            "manifest_path": None,
            "sim_dir": None,
            "launcher": None,
        }

    if boot.get("role") != "boot":
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [f"component {boot_id} has role={boot.get('role')}, expected boot"],
            "manifest": {},
            "manifest_path": None,
            "sim_dir": None,
            "launcher": None,
        }

    topology = (family.get("build") or {}).get("topology")
    if topology and topology not in (boot.get("topologies") or []):
        return {
            "ok": False,
            "built": 0,
            "skipped": 0,
            "errors": [
                f"boot component {boot_id} does not support topology={topology}; "
                f"supported: {', '.join(boot.get('topologies') or [])}"
            ],
            "manifest": {},
            "manifest_path": None,
            "sim_dir": None,
            "launcher": None,
        }

    return {
        "ok": False,
        "built": 0,
        "skipped": 0,
        "errors": [
            f"boot component {boot_id} loaded "
            f"(entry={boot.get('entry')}, firmware={boot.get('firmware')}, "
            f"topology={topology}), but the boot-image builder is not implemented yet"
        ],
        "manifest": {},
        "manifest_path": None,
        "sim_dir": None,
        "launcher": None,
    }
