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
    boot_id = (family.get("build") or {}).get("boot") or family.get("boot")
    if not boot_id:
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

    try:
        boot = spec.load_boot_provider(Path(root), boot_id)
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

    return {
        "ok": False,
        "built": 0,
        "skipped": 0,
        "errors": [
            f"boot provider {boot['id']} loaded "
            f"(entry={boot['entry']}, firmware={boot.get('firmware')}), "
            "but the boot-image builder is not implemented yet"
        ],
        "manifest": {},
        "manifest_path": None,
        "sim_dir": None,
        "launcher": None,
    }
