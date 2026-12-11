# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: MIT
# Date: 2026-12-10

from __future__ import annotations

import difflib
import shutil
import sys
from pathlib import Path

import click
import jsonschema
import yaml

from . import __version__, builder, compare as compare_mod, compose as compose_mod, hints, runner, spec, system_runner, system_verifier, tutor as tutor_mod, util, verifier

CODE_MAP = {
    "OA_INVALID": 2,
    "OA_NOT_FOUND": 2,
    "OA_BUILD_FAILED": 3,
    "OA_RUN_FAILED": 4,
    "OA_VERIFY_FAILED": 5,
    "OA_TOOLCHAIN_MISSING": 6,
    "OA_CONFLICT": 7,
    "OA_NOT_BUILT": 4,
}


def _finish(env: dict, as_json: bool) -> None:
    util.emit(env, as_json)
    if not env["ok"]:
        code = CODE_MAP.get((env.get("error") or {}).get("code"), 1)
        raise SystemExit(code)


def _project(dir: str | None) -> Path:
    if dir:
        p = Path(dir).resolve()
        if not (p / ".osa" / "project.yml").exists():
            raise RuntimeError(f"not an OS-Anything project: {p}")
        return p
    proj = util.find_project()
    if proj is None:
        raise RuntimeError("not an OS-Anything project (no .osa/project.yml); run `osa init`")
    return proj


def _tool(name: str, path: str | None = None) -> str | None:
    return shutil.which(name, path=path)


@click.group()
@click.version_option(__version__, prog_name="osa")
def main() -> None:
    """OS-Anything harness: build, run, verify, and teach OS seeds."""


@main.command("doctor")
@click.option("--json", "as_json", is_flag=True, help="machine-readable output")
def doctor_cmd(as_json: bool) -> None:
    project = Path.cwd()
    env = builder.build_env(project)

    def check(name: str, required: bool, path: str | None) -> dict:
        return {
            "name": name,
            "required": required,
            "ok": bool(path),
            "path": path,
        }

    tools = [
        check("python", True, sys.executable),
        check("click", True, getattr(click, "__file__", None)),
        check("pyyaml", True, getattr(yaml, "__file__", None)),
        check("jsonschema", True, getattr(jsonschema, "__file__", None)),
        check("gcc", True, _tool("gcc", env.get("PATH"))),
        check("make", True, _tool("make", env.get("PATH"))),
        check("ya (yymake)", False, _tool("ya", env.get("PATH"))),
        check("cargo", False, _tool("cargo", env.get("PATH"))),
        check("qemu-system-x86_64", False, _tool("qemu-system-x86_64", env.get("PATH"))),
        check("arm-none-eabi-gcc", False, _tool("arm-none-eabi-gcc", env.get("PATH"))),
        check("aarch64-none-elf-gcc", False, _tool("aarch64-none-elf-gcc", env.get("PATH"))),
        check("riscv64-none-elf-gcc", False, _tool("riscv64-none-elf-gcc", env.get("PATH"))),
        check("qemu-system-arm", False, _tool("qemu-system-arm", env.get("PATH"))),
        check("qemu-system-aarch64", False, _tool("qemu-system-aarch64", env.get("PATH"))),
    ]

    missing = [t["name"] for t in tools if t["required"] and not t["ok"]]
    optional = [t["name"] for t in tools if not t["required"] and not t["ok"]]

    summary = "ready" if not missing else "missing required: " + ", ".join(missing)
    if optional:
        summary += "; optional missing: " + ", ".join(optional)

    _finish(
        util.envelope(True, "doctor", data={"summary": summary, "tools": tools}),
        as_json,
    )


@main.command("toolchains")
@click.option("--json", "as_json", is_flag=True)
def toolchains_cmd(as_json: bool) -> None:
    root = util.repo_root()
    items = []
    for path in sorted((root / "toolchains").glob("*/toolchain.yml")):
        try:
            doc = yaml.safe_load(path.read_text(encoding="utf-8"))
            items.append(
                {
                    "id": doc["id"],
                    "language": doc["language"],
                    "build": doc["build"]["system"],
                    "ui": doc["ui"]["framework"],
                    "version": doc["version"],
                }
            )
        except Exception as exc:
            items.append({"id": path.parent.name, "error": str(exc)})

    lines = [f"{i['id']:12} {i.get('language',''):6} {i.get('build',''):10} {i.get('ui','')}" for i in items]
    _finish(
        util.envelope(True, "toolchains", data={"summary": "\n".join(lines), "toolchains": items}),
        as_json,
    )


@main.command("list")
@click.option("--json", "as_json", is_flag=True)
def list_cmd(as_json: bool) -> None:
    root = util.repo_root()
    seeds = []
    for component in spec.list_teachables(root):
        if "error" in component:
            seeds.append({"id": component.get("id", "?"), "error": component["error"]})
            continue
        teaching = component.get("teaching") or {}
        seeds.append(
            {
                "id": component["id"],
                "component": component["id"],
                "version": component["version"],
                "language": component["language"],
                "toolchains": component.get("toolchains") or [],
                "provides": component.get("provides") or [],
                "concepts": [c["name"] for c in teaching.get("concepts") or []],
            }
        )

    lines = []
    for s in seeds:
        lines.append(
            f"{s['id']:10} {s.get('language',''):6} "
            f"{','.join(s.get('toolchains') or []):20} {', '.join(s.get('concepts') or [])}"
        )
    _finish(
        util.envelope(True, "list", data={"summary": "\n".join(lines), "seeds": seeds}),
        as_json,
    )


@main.command("components")
@click.option("--json", "as_json", is_flag=True)
def components_cmd(as_json: bool) -> None:
    root = util.repo_root()
    items = []
    for doc in spec.list_components(root):
        if "error" in doc:
            items.append({"id": doc.get("id", "?"), "error": doc["error"]})
            continue
        items.append(
            {
                "id": doc["id"],
                "category": doc.get("category") or "-",
                "description": doc.get("description", ""),
                "author": doc.get("author", ""),
                "license": doc.get("license", ""),
                "version": doc["version"],
                "status": doc.get("status", "draft"),
                "language": doc["language"],
                "targets": doc.get("targets") or [],
                "provides": doc.get("provides") or [],
                "implementations": list((doc.get("implementations") or {}).keys()),
            }
        )

    lines = []
    for i in items:
        if "error" in i:
            lines.append(f"{i['id']:12} ERROR {i['error']}")
        else:
            lines.append(
                f"{i['id']:12} {i['category']:10} {i['version']:8} {i['status']:12} "
                f"{i['language']:6} {', '.join(i['implementations'])}"
            )
    _finish(
        util.envelope(True, "components", data={"summary": "\n".join(lines), "components": items}),
        as_json,
    )


@main.command("interfaces")
@click.option("--json", "as_json", is_flag=True)
def interfaces_cmd(as_json: bool) -> None:
    root = util.repo_root()
    items = []
    for doc in spec.list_interfaces(root):
        if "error" in doc:
            items.append({"id": doc.get("id", "?"), "error": doc["error"]})
            continue
        items.append(
            {
                "id": doc["id"],
                "version": doc["version"],
                "status": doc["status"],
                "summary": doc["summary"],
                "methods": [m["name"] for m in doc.get("methods", [])],
                "languages": (doc.get("compatibility") or {}).get("languages", []),
            }
        )

    lines = []
    for i in items:
        if "error" in i:
            lines.append(f"{i['id']:18} ERROR {i['error']}")
        else:
            lines.append(
                f"{i['id']:18} {i['version']:8} {i['status']:12} "
                f"{', '.join(i['methods'])}"
            )
    _finish(
        util.envelope(True, "interfaces", data={"summary": "\n".join(lines), "interfaces": items}),
        as_json,
    )


@main.command("init")
@click.argument("seed_id")
@click.option("--dir", "target_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--toolchain", "toolchain_id", default="native", show_default=True)
@click.option("--force", is_flag=True, help="overwrite a non-empty target directory")
@click.option("--json", "as_json", is_flag=True)
def init_cmd(seed_id: str, target_dir: Path | None, toolchain_id: str, force: bool, as_json: bool) -> None:
    try:
        root = util.repo_root()
        component, teaching = spec.load_teaching(root, seed_id)
        spec.load_toolchain(root, toolchain_id)

        supported = component.get("toolchains") or []
        if supported and toolchain_id not in supported:
            raise RuntimeError(
                f"component {component['id']} does not support toolchain {toolchain_id}; "
                f"supported: {', '.join(supported)}"
            )

        dst = (target_dir or (Path.cwd() / seed_id)).resolve()
        component_dir = spec.component_dir(root, component["id"])
        base_dir = root / "components" / "_base"
        if base_dir.is_dir():
            util.copy_tree(base_dir, dst, force=force)
            util.copy_into(component_dir, dst)
        else:
            util.copy_tree(component_dir, dst, force=force)

        meta = {
            "apiVersion": "osa/v0",
            "component": component["id"],
            "component_version": component["version"],
            "toolchain": toolchain_id,
            "root": str(root.resolve()),
            "source": str(component_dir.resolve()),
            "created": util.now_iso(),
        }
        util.save_yaml(dst / ".osa" / "project.yml", meta)
        util.save_state(
            dst,
            {
                "component": component["id"],
                "toolchain": toolchain_id,
                "status": "initialized",
                "hints": {},
            },
        )

        _finish(
            util.envelope(
                True,
                "init",
                data={
                    "summary": f"initialized {component['id']}@{component['version']} "
                    f"in {dst} with toolchain {toolchain_id}",
                    "project": str(dst),
                    "component": component["id"],
                    "toolchain": toolchain_id,
                    "next": f"cd {dst} && osa build",
                },
                seed=component["id"],
                target=toolchain_id,
                next="build",
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("init", "OA_INVALID", str(exc)), as_json)


@main.command("build")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--json", "as_json", is_flag=True)
def build_cmd(project_dir: Path | None, as_json: bool) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        _finish(builder.build(project), as_json)
    except Exception as exc:
        _finish(util.fail("build", "OA_BUILD_FAILED", str(exc)), as_json)


@main.command("run")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--json", "as_json", is_flag=True)
@click.argument("args", nargs=-1, type=click.UNPROCESSED)
def run_cmd(project_dir: Path | None, as_json: bool, args: tuple[str, ...]) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        _finish(runner.run(project, list(args) or None), as_json)
    except Exception as exc:
        _finish(util.fail("run", "OA_RUN_FAILED", str(exc)), as_json)


@main.command("run-system")
@click.argument("path", type=click.Path(exists=True, file_okay=False, path_type=Path))
@click.option("--component", "component", default=None, help="only run one component")
@click.option("--workload", "workload", default=None, help="override the manifest workload")
@click.option("--seed", type=int, default=1, show_default=True)
@click.option("--json", "as_json", is_flag=True)
def run_system_cmd(
    path: Path, component: str | None, workload: str | None, seed: int, as_json: bool
) -> None:
    try:
        _finish(system_runner.run_system(path, component, workload, seed), as_json)
    except Exception as exc:
        _finish(util.fail("run-system", "OA_RUN_FAILED", str(exc)), as_json)


@main.command("tutor")
@click.argument("path", type=click.Path(exists=True, file_okay=False, path_type=Path))
@click.option(
    "--baseline",
    "baseline_path",
    type=click.Path(exists=True, file_okay=False, path_type=Path),
    default=None,
    help="baseline sim bundle to compare against",
)
@click.option("--component", "component", default=None, help="only tutor one component")
@click.option("--json", "as_json", is_flag=True)
def tutor_cmd(
    path: Path,
    baseline_path: Path | None,
    component: str | None,
    as_json: bool,
) -> None:
    try:
        _finish(tutor_mod.tutor(path, baseline_path, component), as_json)
    except Exception as exc:
        _finish(util.fail("tutor", "OA_INVALID", str(exc)), as_json)


@main.command("compare")
@click.argument("a", type=click.Path(exists=True, file_okay=False, path_type=Path))
@click.argument("b", type=click.Path(exists=True, file_okay=False, path_type=Path))
@click.option("--component", "component", default=None, help="only compare one component")
@click.option("--workload", "workload", default=None, help="override the workload")
@click.option("--seed", type=int, default=1, show_default=True)
@click.option("--json", "as_json", is_flag=True)
def compare_cmd(
    a: Path,
    b: Path,
    component: str | None,
    workload: str | None,
    seed: int,
    as_json: bool,
) -> None:
    try:
        _finish(compare_mod.compare(a, b, component, workload, seed), as_json)
    except Exception as exc:
        _finish(util.fail("compare", "OA_RUN_FAILED", str(exc)), as_json)


@main.command("verify-system")
@click.argument("path", type=click.Path(exists=True, file_okay=False, path_type=Path))
@click.option("--component", "component", default=None, help="only verify one component")
@click.option("--json", "as_json", is_flag=True)
def verify_system_cmd(path: Path, component: str | None, as_json: bool) -> None:
    try:
        _finish(system_verifier.verify_system(path, component), as_json)
    except Exception as exc:
        _finish(util.fail("verify-system", "OA_VERIFY_FAILED", str(exc)), as_json)


@main.command("verify")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--json", "as_json", is_flag=True)
def verify_cmd(project_dir: Path | None, as_json: bool) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        _finish(verifier.verify(project), as_json)
    except Exception as exc:
        _finish(util.fail("verify", "OA_VERIFY_FAILED", str(exc)), as_json)


@main.command("status")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--json", "as_json", is_flag=True)
def status_cmd(project_dir: Path | None, as_json: bool) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        meta = util.project_meta(project)
        state = util.load_state(project)
        last = state.get("last_verify")

        if last:
            suites = last.get("suites") or []
            passed = sum(1 for s in suites if s.get("ok"))
            failed = [s["id"] for s in suites if not s.get("ok")]
            concepts = []
            for s in suites:
                if not s.get("ok"):
                    for c in s.get("concepts") or []:
                        if c not in concepts:
                            concepts.append(c)
            summary = f"{passed}/{len(suites)} suites passed"
            if failed:
                summary += f"; failed: {', '.join(failed)}"
        else:
            passed = 0
            suites = []
            failed = []
            concepts = []
            summary = "initialized; build and verify to get a score"

        binary = state.get("binary")
        if not binary:
            nxt = "build"
        elif not last:
            nxt = "verify"
        elif last.get("ok"):
            nxt = "explain"
        else:
            nxt = "hint"

        _finish(
            util.envelope(
                True,
                "status",
                data={
                    "summary": summary,
                    "component": f"{meta.get('component', meta.get('seed'))}"
                    f"@{meta.get('component_version', meta.get('seed_version','?'))}",
                    "toolchain": meta["toolchain"],
                    "passed": passed,
                    "total": len(suites),
                    "failed": failed,
                    "concepts": concepts,
                    "hints": state.get("hints") or {},
                },
                seed=meta.get("component", meta.get("seed")),
                next=nxt,
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("status", "OA_INVALID", str(exc)), as_json)


@main.command("hint")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--level", type=click.IntRange(1, 3), default=1, show_default=True)
@click.option("--json", "as_json", is_flag=True)
def hint_cmd(project_dir: Path | None, level: int, as_json: bool) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        _finish(hints.get_hint(project, level), as_json)
    except Exception as exc:
        _finish(util.fail("hint", "OA_INVALID", str(exc)), as_json)


@main.command("explain")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--json", "as_json", is_flag=True)
def explain_cmd(project_dir: Path | None, as_json: bool) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        _finish(hints.explain(project), as_json)
    except Exception as exc:
        _finish(util.fail("explain", "OA_INVALID", str(exc)), as_json)


@main.command("diff")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--json", "as_json", is_flag=True)
def diff_cmd(project_dir: Path | None, as_json: bool) -> None:
    try:
        project = _project(str(project_dir) if project_dir else None)
        meta = util.project_meta(project)
        source = Path(meta["source"])
        ignore_dirs = {"build", "runs", ".osa", "__pycache__", ".cache"}

        changes = []
        for src in source.rglob("*"):
            if not src.is_file():
                continue
            rel = src.relative_to(source)
            if any(part in ignore_dirs for part in rel.parts):
                continue
            dst = project / rel
            if not dst.exists():
                changes.append({"file": str(rel), "status": "deleted"})
            elif src.read_bytes() != dst.read_bytes():
                changes.append({"file": str(rel), "status": "modified"})

        for dst in project.rglob("*"):
            if not dst.is_file():
                continue
            rel = dst.relative_to(project)
            if any(part in ignore_dirs for part in rel.parts):
                continue
            if not (source / rel).exists():
                changes.append({"file": str(rel), "status": "added"})

        lines = [f"{c['status']:8} {c['file']}" for c in changes] or ["no changes"]
        _finish(
            util.envelope(True, "diff", data={"summary": "\n".join(lines), "changes": changes}),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("diff", "OA_INVALID", str(exc)), as_json)


@main.command("validate")
@click.argument("path", type=click.Path(exists=True, dir_okay=False, path_type=Path))
@click.option("--json", "as_json", is_flag=True)
def validate_cmd(path: Path, as_json: bool) -> None:
    try:
        root = util.repo_root(path.parent)
        doc = spec.validate_file(root, path)
        _finish(
            util.envelope(
                True,
                "validate",
                data={"summary": f"valid {doc.get('kind')}: {path}", "kind": doc.get("kind")},
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("validate", "OA_INVALID", str(exc)), as_json)


@main.command("compose")
@click.argument("system_path", type=click.Path(exists=True, dir_okay=False, path_type=Path))
@click.option("--toolchain", "toolchain_id", default=None)
@click.option("--build", "do_build", is_flag=True, help="build the sim bundle after compose")
@click.option(
    "--implementation",
    "implementation",
    default="default",
    show_default=True,
    help="implementation to build: default | baseline",
)
@click.option("--json", "as_json", is_flag=True)
def compose_cmd(
    system_path: Path,
    toolchain_id: str | None,
    do_build: bool,
    implementation: str,
    as_json: bool,
) -> None:
    try:
        root = util.repo_root(system_path.parent)
        _finish(
            compose_mod.compose(
                root,
                system_path,
                toolchain_id,
                do_build=do_build,
                implementation=implementation,
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("compose", "OA_CONFLICT", str(exc)), as_json)


@main.command("plan")
@click.argument("system_path", type=click.Path(exists=True, dir_okay=False, path_type=Path))
@click.option("--toolchain", "toolchain_id", default=None)
@click.option("--json", "as_json", is_flag=True)
def plan_cmd(system_path: Path, toolchain_id: str | None, as_json: bool) -> None:
    """Print the resolved profile chain without writing or building."""
    try:
        root = util.repo_root(system_path.parent)
        result = compose_mod.compose(
            root,
            system_path,
            toolchain_id,
            do_build=False,
            persist=False,
        )
        result["command"] = "plan"
        if result.get("ok"):
            result["data"]["summary"] = compose_mod.render_plan(
                result["data"]["plan"], system_path
            )
        _finish(result, as_json)
    except Exception as exc:
        _finish(util.fail("plan", "OA_CONFLICT", str(exc)), as_json)


if __name__ == "__main__":
    main()
