# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import difflib
import shutil
import sys
from pathlib import Path

import click
import jsonschema
import yaml

from . import __version__, abi_verifier, builder, compare as compare_mod, compose as compose_mod, dts, flash as flash_mod, hints, host_tests, hub as hub_mod, image_verifier, interface_verifier, packager, pipeline, run_config as run_config_mod, runner, spec, system_runner, system_verifier, thirdparty, tutor as tutor_mod, util, verifier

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


def _system_root_profile(target: str) -> tuple[Path, Path]:
    base_root = util.repo_root()
    profile = pipeline.resolve_profile(base_root, target)
    # A profile path may live in a packaged source tree with its own
    # components/, toolchains/ and system/ root.
    root = util.repo_root(profile.parent)
    return root, profile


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


_last_progress_len = 0


def _render_progress_bar(percent: int, label: str) -> None:
    global _last_progress_len
    if not sys.stderr.isatty():
        return
    width = 24
    filled = max(0, min(width, width * percent // 100))
    bar = "#" * filled + "-" * (width - filled)
    line = f"[osa] [{bar}] {percent:3d}%  {label}"
    # A shorter label must erase the tail of the previous, longer line.
    pad = max(0, _last_progress_len - len(line))
    print(
        "\r" + line + (" " * pad),
        end="",
        file=sys.stderr,
        flush=True,
    )
    if percent >= 100:
        print(file=sys.stderr)
        _last_progress_len = 0
    else:
        _last_progress_len = len(line)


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
        check("qemu-system-i386", False, _tool("qemu-system-i386", env.get("PATH"))),
        check("arm-none-eabi-gcc", False, _tool("arm-none-eabi-gcc", env.get("PATH"))),
        check("aarch64-none-elf-gcc", False, _tool("aarch64-none-elf-gcc", env.get("PATH"))),
        check("riscv64-none-elf-gcc", False, _tool("riscv64-none-elf-gcc", env.get("PATH"))),
        check("qemu-system-arm", False, _tool("qemu-system-arm", env.get("PATH"))),
        check("qemu-system-aarch64", False, _tool("qemu-system-aarch64", env.get("PATH"))),
    ]
    for name, required, path in flash_mod.doctor_tools():
        tools.append(check(name, required, path))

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


def _component_items(root: Path) -> list[dict]:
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
    return items


def _component_lines(items: list[dict]) -> list[str]:
    lines = []
    for item in items:
        if "error" in item:
            lines.append(f"{item['id']:14} ERROR {item['error']}")
            continue
        lines.append(
            f"{item['id']:14} {item['category']:11} {item['version']:8} "
            f"{item['status']:12} {item['language']:6} "
            f"{item['description']}"
        )
    return lines


def _seed_items(root: Path) -> list[dict]:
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
    return seeds


@main.command("list", help="List all components with descriptions (same as components).")
@click.option("--json", "as_json", is_flag=True)
def list_cmd(as_json: bool) -> None:
    root = util.repo_root()
    items = _component_items(root)
    lines = _component_lines(items)
    _finish(
        util.envelope(True, "list", data={"summary": "\n".join(lines), "components": items}),
        as_json,
    )


@main.command("seeds", help="List teachable components only.")
@click.option("--json", "as_json", is_flag=True)
def seeds_cmd(as_json: bool) -> None:
    root = util.repo_root()
    seeds = _seed_items(root)
    lines = [
        f"{s['id']:10} {s.get('language',''):6} "
        f"{','.join(s.get('toolchains') or []):20} {', '.join(s.get('concepts') or [])}"
        for s in seeds
    ]
    _finish(
        util.envelope(True, "seeds", data={"summary": "\n".join(lines), "seeds": seeds}),
        as_json,
    )


@main.command("components", help="List all components with descriptions.")
@click.option("--json", "as_json", is_flag=True)
def components_cmd(as_json: bool) -> None:
    root = util.repo_root()
    items = _component_items(root)
    lines = _component_lines(items)
    _finish(
        util.envelope(True, "components", data={"summary": "\n".join(lines), "components": items}),
        as_json,
    )


def _component_detail(root: Path, component_id: str) -> dict:
    doc = spec.load_component(root, component_id)
    lines = [
        f"{doc['id']}@{doc['version']}  [{doc.get('status', 'draft')}]  role={doc.get('role', '-')}",
        f"description: {doc.get('description', '')}",
        f"author: {doc.get('author', '')}",
        f"license: {doc.get('license', '')}",
        f"language: {doc.get('language', '')}",
        f"targets: {', '.join(doc.get('targets') or [])}",
        f"toolchains: {', '.join(doc.get('toolchains') or [])}",
        f"provides: {', '.join(doc.get('provides') or [])}",
        f"requires: {', '.join(doc.get('requires') or [])}",
        "implementations:",
    ]
    for name, impl in (doc.get("implementations") or {}).items():
        sources = []
        if impl.get("source"):
            sources.append(str(impl["source"]))
        for arch in ("arm64", "riscv64", "riscv32", "xtensa", "x86_64", "x86", "arm"):
            arch_build = impl.get(arch) or {}
            if arch_build.get("source"):
                sources.append(f"{arch}:{arch_build['source']}")
        lines.append(
            f"  {name}: {', '.join(sources) or '-'} - {impl.get('description', '')}"
        )
    teaching = doc.get("teaching") or {}
    if teaching:
        lines.append("teaching concepts:")
        for concept in teaching.get("concepts") or []:
            lines.append(f"  {concept.get('id', '')}: {concept.get('name', '')}")
    return {"summary": "\n".join(lines), "component": doc}


def _show_component(component_id: str, as_json: bool, command: str) -> None:
    try:
        data = _component_detail(util.repo_root(), component_id)
        _finish(util.envelope(True, command, data=data), as_json)
    except Exception as exc:
        _finish(util.fail(command, "OA_NOT_FOUND", str(exc)), as_json)


@main.command("test", help="Build and run host unit tests declared in component.yml.")
@click.option("--json", "as_json", is_flag=True)
@click.option("--component", "component_id", default=None)
def test_cmd(as_json: bool, component_id: str | None) -> None:
    root = util.repo_root()
    results = host_tests.run(root, component_id)
    if not results:
        _finish(
            util.envelope(True, "test", data={"summary": "no host tests", "tests": []}),
            as_json,
        )
        return

    lines = [
        f"{r['component']}/{r['id']}  "
        f"{'ok' if r.get('ok') else 'FAIL'}  "
        f"{r.get('seconds', 0)}s"
        for r in results
    ]
    ok = all(r.get("ok") for r in results)
    env = util.envelope(
        ok,
        "test",
        data={"summary": "\n".join(lines), "tests": results},
        error=None
        if ok
        else {
            "code": "OA_VERIFY_FAILED",
            "message": "host tests failed",
            "fix": "inspect data.tests for compile/run output",
        },
    )
    _finish(env, as_json)


@main.command("component", help="Show one component in detail.")
@click.argument("component_id")
@click.option("--json", "as_json", is_flag=True)
def component_cmd(component_id: str, as_json: bool) -> None:
    _show_component(component_id, as_json, "component")


@main.command("show", help="Alias of component.")
@click.argument("component_id")
@click.option("--json", "as_json", is_flag=True)
def show_cmd(component_id: str, as_json: bool) -> None:
    _show_component(component_id, as_json, "show")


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


@main.command("dts", help="Summarize a .dts/.dtb board tree and emit or check a platform.")
@click.argument("path", type=click.Path(exists=True, dir_okay=False, path_type=Path))
@click.option("--json", "as_json", is_flag=True)
@click.option(
    "--emit-platform",
    type=click.Path(dir_okay=False, path_type=Path),
    default=None,
    help="write a platform.yml generated from the tree",
)
@click.option(
    "--base",
    type=click.Path(exists=True, dir_okay=False, path_type=Path),
    default=None,
    help="existing platform.yml whose curated fields/notes are preserved",
)
@click.option(
    "--check-platform",
    type=click.Path(exists=True, dir_okay=False, path_type=Path),
    default=None,
    help="compare the tree against an existing platform.yml",
)
@click.option("--id", "platform_id", default=None, help="platform id for --emit-platform")
@click.option("--boot", default=None, help="boot component id for --emit-platform")
@click.option(
    "--firmware",
    type=click.Choice(["uefi", "bios", "uboot", "opensbi", "qemu", "baremetal"]),
    default=None,
)
@click.option(
    "--arch",
    type=click.Choice(["x86", "x86_64", "arm", "arm64", "riscv32", "riscv64", "xtensa"]),
    default=None,
)
@click.option("--force", is_flag=True, help="overwrite an existing --emit-platform file")
def dts_cmd(
    path: Path,
    as_json: bool,
    emit_platform: Path | None,
    base: Path | None,
    check_platform: Path | None,
    platform_id: str | None,
    boot: str | None,
    firmware: str | None,
    arch: str | None,
    force: bool,
) -> None:
    try:
        if base and not emit_platform:
            raise RuntimeError("--base requires --emit-platform")
        info = dts.summarize(path)
        data = {
            "summary": dts.render_summary(info),
            "hardware": info,
        }
        extra: list[str] = []

        if check_platform:
            checked = util.load_yaml(check_platform)
            spec.validate_doc(util.repo_root(), checked)
            report = dts.compare_platform(info, checked)
            data["check_platform"] = str(check_platform)
            data["check_report"] = report
            extra.append(dts.render_platform_report(report))

        if emit_platform:
            if emit_platform.exists() and not force:
                raise RuntimeError(
                    f"platform already exists: {emit_platform} (pass --force to overwrite)"
                )
            base_doc = util.load_yaml(base) if base else None
            platform = dts.build_platform(
                info,
                platform_id=platform_id,
                base=base_doc,
                boot=boot,
                firmware=firmware,
                arch=arch,
            )
            spec.validate_doc(util.repo_root(), platform)
            dts.write_platform(emit_platform, platform)
            report = dts.compare_platform(info, platform)
            data["platform"] = platform
            data["platform_path"] = str(emit_platform)
            data["report"] = report
            extra.append(
                f"wrote platform: {emit_platform}\n" + dts.render_platform_report(report)
            )

        if extra:
            data["summary"] = data["summary"] + "\n\n" + "\n\n".join(extra)
        _finish(util.envelope(True, "dts", data=data), as_json)
    except Exception as exc:
        _finish(util.fail("dts", "OA_INVALID", str(exc)), as_json)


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


def _build_overrides(opt_level: str | None,
                     cflags: tuple[str, ...]) -> dict | None:
    overrides: dict = {}
    if opt_level is not None:
        overrides["opt_level"] = opt_level
    if cflags:
        overrides["cflags"] = list(cflags)
    return overrides or None


@main.command("build", help="Build a teaching component or a composed system profile.")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--system", "system_target", default=None, help="profile name/path to compose and build")
@click.option(
    "-j",
    "--jobs",
    type=click.IntRange(min=1),
    default=None,
    metavar="N",
    help="with --system: parallel compile jobs (default: CPU count)",
)
@click.option(
    "--opt-level",
    "opt_level",
    type=click.Choice(["0", "1", "2", "3"]),
    default=None,
    help="override build optimization level (-O0..-O3)",
)
@click.option(
    "--cflag",
    "--cflags",
    "cflags",
    multiple=True,
    help="append extra C compiler flag for system build (repeatable)",
)
@click.option("--quiet", "-q", is_flag=True, help="suppress the progress bar")
@click.option("--json", "as_json", is_flag=True)
def build_cmd(
    project_dir: Path | None,
    system_target: str | None,
    jobs: int | None,
    opt_level: str | None,
    cflags: tuple[str, ...],
    quiet: bool,
    as_json: bool,
) -> None:
    def progress(percent: int, label: str) -> None:
        if not as_json and not quiet:
            _render_progress_bar(percent, label)

    try:
        if jobs is not None and not system_target:
            raise RuntimeError("-j/--jobs requires --system <profile>")
        if (opt_level is not None or cflags) and not system_target:
            raise RuntimeError("--opt-level/--cflag require --system <profile>")
        if system_target:
            if project_dir:
                raise RuntimeError("--dir cannot be combined with --system")
            root, profile = _system_root_profile(system_target)
            if not as_json and not quiet:
                print(f"[osa] 构建系统：{system_target} ...", file=sys.stderr, flush=True)
            result = compose_mod.compose(
                root,
                profile,
                do_build=True,
                progress=progress,
                jobs=jobs,
                build_overrides=_build_overrides(opt_level, cflags),
            )
            _finish(result, as_json)
            return
        project = _project(str(project_dir) if project_dir else None)
        _finish(builder.build(project, progress=progress), as_json)
    except Exception as exc:
        _finish(util.fail("build", "OA_BUILD_FAILED", str(exc)), as_json)


@main.command("flash", help="Flash a composed metal system image using the profile's flash backend.")
@click.option("--system", "system_target", default=None, help="profile name/path to flash")
@click.option(
    "--method",
    "flash_method",
    default=None,
    help="override flash backend method (e.g. rockchip-maskrom, allwinner-fel)",
)
@click.option(
    "--image",
    "image_path",
    type=click.Path(exists=True, dir_okay=False, path_type=Path),
    default=None,
    help="image file (default: from flash.image or out/<profile>/<version>/<target>/image/)",
)
@click.option(
    "--loader",
    "loader_path",
    type=click.Path(exists=True, dir_okay=False, path_type=Path),
    default=None,
    help="optional backend loader image (Rockchip: rkloader.img)",
)
@click.option(
    "--option",
    "extra_options",
    multiple=True,
    metavar="KEY=VALUE",
    help="backend-specific option (repeatable)",
)
@click.option("--no-verify", "do_verify", flag_value=False, default=True, help="skip readback verification")
@click.option("--no-reset", "do_reset", flag_value=False, default=True, help="do not reset the device after flashing")
@click.option("--timeout", type=float, default=10.0, show_default=True, help="seconds to wait for the device")
@click.option("--json", "as_json", is_flag=True)
@click.argument("target", required=False)
def flash_cmd(
    system_target: str | None,
    flash_method: str | None,
    image_path: Path | None,
    loader_path: Path | None,
    extra_options: tuple[str, ...],
    do_verify: bool,
    do_reset: bool,
    timeout: float,
    as_json: bool,
    target: str | None,
) -> None:
    def progress(message: str) -> None:
        if not as_json:
            print(message, file=sys.stderr, flush=True)

    def parse_option(item: str) -> tuple[str, object]:
        if "=" not in item:
            raise RuntimeError(f"invalid --option '{item}' (expected KEY=VALUE)")
        key, value = item.split("=", 1)
        key = key.strip()
        if not key:
            raise RuntimeError(f"invalid --option '{item}' (empty key)")
        lowered = value.strip().lower()
        if lowered in ("true", "yes", "on"):
            return key, True
        if lowered in ("false", "no", "off"):
            return key, False
        try:
            return key, int(value, 0)
        except ValueError:
            return key, value

    try:
        if target and system_target and target != system_target:
            raise RuntimeError("specify the profile once (option or positional)")
        profile_target = system_target or target
        if not profile_target:
            raise RuntimeError("flash requires --system <profile> or a profile argument")
        options = dict(parse_option(item) for item in extra_options)
        root, profile = _system_root_profile(profile_target)
        result = flash_mod.flash_system(
            root,
            profile,
            image=image_path,
            loader=loader_path,
            verify=do_verify,
            reset=do_reset,
            timeout=timeout,
            method=flash_method,
            options=options,
            progress=progress,
        )
        _finish(result, as_json)
    except Exception as exc:
        _finish(util.fail("flash", "OA_RUN_FAILED", str(exc)), as_json)


@main.command("package", help="Package a system profile or component source, or built system binaries, for hub distribution.")
@click.option("--system", "system_target", default=None, help="profile name/path to package")
@click.option("--component", "component_target", default=None, help="component id (or category/id) to package")
@click.option("--binary", "binary", is_flag=True, help="package built system binaries (simulator or firmware image) instead of source")
@click.option("--all", "all_targets", is_flag=True, help="package all profiles/components into hub/")
@click.option("--kind", "all_kind", type=click.Choice(["all", "system", "component"]), default="all", show_default=True, help="selection for --all")
@click.option("--verify", "--run", "verify_run", is_flag=True, help="run verification after packaging and write .result.json/.result.log sidecars")
@click.option("--screenshot", is_flag=True, help="generate a QEMU runtime terminal preview from verify output (implies --verify; forces replacing existing preview)")
@click.option("--output", "-o", type=click.Path(path_type=Path), default=None,
              help="output directory or .tar.gz/.tgz/.tar/.zip archive (default: hub/<name>-<version>-src.tar.gz or hub/binaries/<name>-<version>-<target>-<arch>-bin.tar.gz for --binary)")
@click.option("--json", "as_json", is_flag=True)
@click.argument("target", required=False)
def package_cmd(
    system_target: str | None,
    component_target: str | None,
    binary: bool,
    all_targets: bool,
    all_kind: str,
    verify_run: bool,
    screenshot: bool,
    output: Path | None,
    as_json: bool,
    target: str | None,
) -> None:
    try:
        if screenshot:
            verify_run = True
        if all_targets:
            if system_target or component_target or target or output is not None:
                raise RuntimeError("--all cannot be combined with a target or --output")
            root = util.repo_root()
            result = packager.package_all(
                root,
                all_kind,
                verify_run=verify_run,
                screenshot=screenshot,
                binary=binary,
            )
            if not result["ok"]:
                _finish(
                    util.envelope(
                        False, "package", data=result,
                        error={
                            "code": "OA_BUILD_FAILED",
                            "message": result["summary"],
                            "fix": "inspect data.errors and data.verify_failed",
                        },
                    ),
                    as_json,
                )
            _finish(util.envelope(True, "package", data=result), as_json)
            return
        if system_target and component_target:
            raise RuntimeError("--system and --component are mutually exclusive")
        if target and (system_target or component_target):
            if target != (system_target or component_target):
                raise RuntimeError("specify the target once (option or positional)")
        if component_target:
            if binary:
                raise RuntimeError(
                    "--binary is only supported for system packages"
                )
            if screenshot:
                raise RuntimeError(
                    "--screenshot is only supported for system packages"
                )
            root = util.repo_root()
            if output is None:
                output = packager.default_component_output_path(root, component_target)
            result = packager.package_component(
                root, component_target, output, verify_run=verify_run
            )
        else:
            profile_target = system_target or target
            if not profile_target:
                raise RuntimeError("package requires --system <profile>, --component <id>, --all, or a target argument")
            try:
                root, profile = _system_root_profile(profile_target)
            except Exception:
                if system_target:
                    raise
                if binary:
                    raise RuntimeError(
                        f"binary packaging requires a system profile: {profile_target}"
                    )
                if screenshot:
                    raise RuntimeError(
                        "--screenshot is only supported for system packages"
                    )
                root = util.repo_root()
                if output is None:
                    output = packager.default_component_output_path(root, profile_target)
                result = packager.package_component(
                    root, profile_target, output, verify_run=verify_run
                )
            else:
                if output is None:
                    if binary:
                        output = packager.default_binary_output_path(root, profile)
                    else:
                        output = packager.default_output_path(root, profile)
                result = packager.package_system(
                    root,
                    profile,
                    output,
                    verify_run=verify_run,
                    screenshot=screenshot,
                    binary=binary,
                )
        verify = result.get("verify") if isinstance(result, dict) else None
        if (
            verify_run
            and verify
            and not verify.get("ok")
            and verify.get("status") != "skipped"
        ):
            _finish(
                util.envelope(
                    False,
                    "package",
                    data=result,
                    error={
                        "code": "OA_VERIFY_FAILED",
                        "message": "package verification failed: "
                        + str(verify.get("summary") or ""),
                        "fix": "inspect the .result.log sidecar next to the package",
                    },
                ),
                as_json,
            )
        _finish(util.envelope(True, "package", data=result), as_json)
    except SystemExit:
        raise
    except Exception as exc:
        _finish(util.fail("package", "OA_INVALID", str(exc)), as_json)


@main.command("install", help="Install a component package from the local hub/ directory or --from a package.")
@click.argument("component", required=False)
@click.option("--from", "source_package", type=click.Path(path_type=Path), default=None,
              help="install directly from an archive or directory package")
@click.option("--version", default=None, help="package version to install")
@click.option("--force", is_flag=True, help="replace an already installed component")
@click.option("--no-verify", is_flag=True, help="skip archive sha256 sidecar verification")
@click.option("--json", "as_json", is_flag=True)
def install_cmd(
    component: str | None,
    source_package: Path | None,
    version: str | None,
    force: bool,
    no_verify: bool,
    as_json: bool,
) -> None:
    try:
        if not component and source_package is None:
            raise RuntimeError("install requires <component> or --from <package>")
        result = hub_mod.install_component(
            util.repo_root(),
            component,
            version=version,
            force=force,
            source_package=source_package,
            verify=not no_verify,
        )
        _finish(util.envelope(True, "install", data=result), as_json)
    except Exception as exc:
        _finish(util.fail("install", "OA_INVALID", str(exc)), as_json)


@main.command("fetch", help="Download and cache a component's third_party source URLs.")
@click.argument("component")
@click.option("--json", "as_json", is_flag=True)
def fetch_cmd(component: str, as_json: bool) -> None:
    try:
        root = util.repo_root()
        doc = spec.load_component(root, component)
        if not thirdparty.has_third_party(doc):
            raise RuntimeError(f"component {component} has no third_party.urls")
        component_dir = spec.component_dir(root, component)
        path = thirdparty.ensure_component_source(root, doc, component_dir)
        _finish(
            util.envelope(
                True,
                "fetch",
                data={
                    "summary": f"fetched {doc.get('id')} -> {path}",
                    "component": doc.get("id"),
                    "path": str(path),
                },
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("fetch", "OA_INVALID", str(exc)), as_json)


@main.command("uninstall", help="Remove a locally installed component from components/.")
@click.argument("component")
@click.option("--json", "as_json", is_flag=True)
def uninstall_cmd(component: str, as_json: bool) -> None:
    try:
        result = hub_mod.uninstall_component(util.repo_root(), component)
        _finish(util.envelope(True, "uninstall", data=result), as_json)
    except Exception as exc:
        _finish(util.fail("uninstall", "OA_INVALID", str(exc)), as_json)


@main.group("hub", invoke_without_command=True,
            help="List, search, inspect, index or verify packages hosted in hub/.")
@click.option("--kind", "kind", type=click.Choice(["system", "component"]), default=None)
@click.option("--json", "as_json", is_flag=True)
@click.pass_context
def hub_group(ctx: click.Context, kind: str | None, as_json: bool) -> None:
    if ctx.invoked_subcommand is not None:
        return
    try:
        _finish(
            util.envelope(
                True, "hub", data=hub_mod.list_hub(util.repo_root(), kind=kind)
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("hub", "OA_INVALID", str(exc)), as_json)


@hub_group.command("search", help="Search packages by name, description, interface or target.")
@click.argument("query")
@click.option("--kind", "kind", type=click.Choice(["system", "component"]), default=None)
@click.option("--json", "as_json", is_flag=True)
def hub_search_cmd(query: str, kind: str | None, as_json: bool) -> None:
    try:
        data = hub_mod.list_hub(util.repo_root(), query=query, kind=kind)
        _finish(util.envelope(True, "hub", data=data), as_json)
    except Exception as exc:
        _finish(util.fail("hub", "OA_INVALID", str(exc)), as_json)


@hub_group.command("info", help="Show metadata and checksum status for one package.")
@click.argument("package")
@click.option("--json", "as_json", is_flag=True)
def hub_info_cmd(package: str, as_json: bool) -> None:
    try:
        data = hub_mod.package_info(util.repo_root(), package)
        _finish(util.envelope(True, "hub", data=data), as_json)
    except Exception as exc:
        _finish(util.fail("hub", "OA_INVALID", str(exc)), as_json)


@hub_group.command("verify", help="Verify sha256 sidecar checksums for hub packages.")
@click.argument("query", required=False)
@click.option("--kind", "kind", type=click.Choice(["system", "component"]), default=None)
@click.option("--json", "as_json", is_flag=True)
def hub_verify_cmd(query: str | None, kind: str | None, as_json: bool) -> None:
    try:
        data = hub_mod.verify_hub(util.repo_root(), query=query, kind=kind)
        if not data["ok"]:
            _finish(
                util.envelope(
                    False, "hub", data=data,
                    error={
                        "code": "OA_VERIFY_FAILED",
                        "message": data["summary"],
                        "fix": "repack changed packages or remove invalid hub entries",
                    },
                ),
                as_json,
            )
        _finish(util.envelope(True, "hub", data=data), as_json)
    except SystemExit:
        raise
    except Exception as exc:
        _finish(util.fail("hub", "OA_INVALID", str(exc)), as_json)


@hub_group.command("index", help="Build the static catalog index.json for the hub website.")
@click.option("--hub-dir", type=click.Path(file_okay=False, path_type=Path), default=None,
              help="hub directory to scan (default: hub/)")
@click.option("--output", "-o", type=click.Path(path_type=Path), default=None,
              help="index output path (default: <hub-dir>/index.json)")
@click.option("--repo", "hub_repo", default=None,
              help="hub repository URL (default: $OSA_HUB_REPO or built-in default)")
@click.option("--source-repo", "source_repo", default=None,
              help="source repository URL (default: $OSA_SOURCE_REPO or built-in default)")
@click.option("--json", "as_json", is_flag=True)
def hub_index_cmd(
    hub_dir: Path | None,
    output: Path | None,
    hub_repo: str | None,
    source_repo: str | None,
    as_json: bool,
) -> None:
    try:
        data = hub_mod.write_index(
            util.repo_root(),
            output=output,
            hub_dir=hub_dir,
            repo=hub_repo,
            source_repo=source_repo,
        )
        _finish(util.envelope(True, "hub", data=data), as_json)
    except Exception as exc:
        _finish(util.fail("hub", "OA_INVALID", str(exc)), as_json)


@main.command("run", help="Run a teaching project, or use --system/--all for composed systems.")
@click.option("--dir", "project_dir", type=click.Path(file_okay=False, path_type=Path), default=None)
@click.option("--system", "system_target", default=None, help="profile name/path: compose, build, and verify one system")
@click.option("--all", "all_systems", is_flag=True, help="validate all contracts and run every host/qemu profile")
@click.option("--build/--no-build", "do_build", default=True, show_default=True)
@click.option("--verify/--no-verify", "do_verify", default=True, show_default=True, help="verify built systems")
@click.option(
    "-j",
    "--jobs",
    type=click.IntRange(min=1),
    default=None,
    metavar="N",
    help="parallel compile jobs for system builds (default: CPU count)",
)
@click.option(
    "--opt-level",
    "opt_level",
    type=click.Choice(["0", "1", "2", "3"]),
    default=None,
    help="with --system/--all: override build optimization level",
)
@click.option(
    "--cflag",
    "--cflags",
    "cflags",
    multiple=True,
    help="with --system/--all: append extra C compiler flag (repeatable)",
)
@click.option(
    "--interactive",
    "-i",
    is_flag=True,
    help="with --system: build an image then attach QEMU to the terminal (skips verify)",
)
@click.option(
    "--screenshot",
    is_flag=True,
    help="with --system/--all: save terminal-style preview.png into each profile directory (requires verify)",
)
@click.option(
    "-c",
    "--config",
    "run_config_name",
    default=None,
    help="with --system --interactive: select a named QEMU run config from profile run.configs",
)
@click.option(
    "--display",
    "display_override",
    default=None,
    help="with --system --interactive: override QEMU display backend (none/cocoa/curses/dbus/gtk/sdl)",
)
@click.option(
    "--serial",
    "serial_override",
    type=click.Choice(list(run_config_mod.RUN_SERIAL_VALUES)),
    default=None,
    help="with --system --interactive: override QEMU serial mode",
)
@click.option(
    "--qemu-arg",
    "qemu_args",
    multiple=True,
    help="with --system --interactive: append one extra QEMU argument (repeatable)",
)
@click.option("--quiet", "-q", is_flag=True, help="suppress progress messages")
@click.option("--json", "as_json", is_flag=True)
@click.argument("args", nargs=-1, type=click.UNPROCESSED)
def run_cmd(
    project_dir: Path | None,
    system_target: str | None,
    all_systems: bool,
    do_build: bool,
    do_verify: bool,
    jobs: int | None,
    opt_level: str | None,
    cflags: tuple[str, ...],
    interactive: bool,
    screenshot: bool,
    run_config_name: str | None,
    display_override: str | None,
    serial_override: str | None,
    qemu_args: tuple[str, ...],
    quiet: bool,
    as_json: bool,
    args: tuple[str, ...],
) -> None:
    def progress(message: str) -> None:
        if not as_json and not quiet:
            print(message, file=sys.stderr, flush=True)

    def build_progress(percent: int, label: str) -> None:
        if not as_json and not quiet:
            _render_progress_bar(percent, label)

    try:
        if jobs is not None and not (all_systems or system_target):
            raise RuntimeError("-j/--jobs requires --system <profile> or --all")
        if (opt_level is not None or cflags) and not (all_systems or system_target):
            raise RuntimeError(
                "--opt-level/--cflag require --system <profile> or --all"
            )
        if all_systems or system_target:
            if project_dir:
                raise RuntimeError("--dir cannot be combined with --system/--all")
            if all_systems and system_target:
                raise RuntimeError("--system and --all are mutually exclusive")
            if interactive and all_systems:
                raise RuntimeError("--interactive cannot be combined with --all")
            if interactive and not system_target:
                raise RuntimeError("--interactive requires --system <profile>")
            run_override_used = bool(
                run_config_name is not None
                or display_override is not None
                or serial_override is not None
                or qemu_args
            )
            if run_override_used and not (interactive and system_target and not all_systems):
                raise RuntimeError(
                    "-c/--config/--display/--serial/--qemu-arg require "
                    "--system <profile> --interactive"
                )
            if display_override is not None:
                run_config_mod.validate_display(display_override)
            if screenshot and interactive:
                raise RuntimeError("--screenshot cannot be combined with --interactive")
            if screenshot and not do_verify:
                raise RuntimeError("--screenshot requires --verify")
            if args:
                raise RuntimeError("program arguments are only valid for teaching project runs")
            if all_systems:
                root = util.repo_root()
                result = pipeline.run_all(
                    root,
                    do_build=do_build,
                    do_verify=do_verify,
                    progress=progress,
                    build_progress=build_progress,
                    screenshot=screenshot,
                    jobs=jobs,
                    build_overrides=_build_overrides(opt_level, cflags),
                )
            else:
                root, profile = _system_root_profile(system_target)
                result = pipeline.run_profile(
                    root,
                    profile,
                    do_build=do_build,
                    do_verify=do_verify,
                    interactive=interactive,
                    run_config=run_config_name,
                    display_override=display_override,
                    serial_override=serial_override,
                    qemu_args=qemu_args,
                    progress=progress,
                    build_progress=build_progress,
                    screenshot=screenshot,
                    jobs=jobs,
                    build_overrides=_build_overrides(opt_level, cflags),
                )
            _finish(result, as_json)
            return
        project = _project(str(project_dir) if project_dir else None)
        progress("[osa] 运行组件 ...")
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


@main.command("verify-component")
@click.argument("component_id")
@click.option("--json", "as_json", is_flag=True)
def verify_component_cmd(component_id: str, as_json: bool) -> None:
    try:
        _finish(abi_verifier.verify_component(util.repo_root(), component_id), as_json)
    except Exception as exc:
        _finish(util.fail("verify-component", "OA_VERIFY_FAILED", str(exc)), as_json)


@main.command("verify-interface")
@click.argument("interface_id")
@click.option("--component", "component_id", default=None, help="only check one provider component")
@click.option("--json", "as_json", is_flag=True)
def verify_interface_cmd(
    interface_id: str,
    component_id: str | None,
    as_json: bool,
) -> None:
    """Verify implementation code functions/signatures against an Interface YAML."""
    try:
        _finish(
            interface_verifier.verify_interface(
                util.repo_root(),
                interface_id,
                component_id=component_id,
            ),
            as_json,
        )
    except Exception as exc:
        _finish(util.fail("verify-interface", "OA_VERIFY_FAILED", str(exc)), as_json)


@main.command("verify-image")
@click.argument("image_dir", type=click.Path(exists=True, file_okay=False, path_type=Path))
@click.option("--json", "as_json", is_flag=True)
def verify_image_cmd(image_dir: Path, as_json: bool) -> None:
    try:
        _finish(image_verifier.verify_image(image_dir), as_json)
    except Exception as exc:
        _finish(util.fail("verify-image", "OA_VERIFY_FAILED", str(exc)), as_json)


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
@click.option(
    "--opt-level",
    "opt_level",
    type=click.Choice(["0", "1", "2", "3"]),
    default=None,
    help="override build optimization level (-O0..-O3)",
)
@click.option(
    "--cflag",
    "--cflags",
    "cflags",
    multiple=True,
    help="append extra C compiler flag for system build (repeatable)",
)
@click.option(
    "-j",
    "--jobs",
    type=click.IntRange(min=1),
    default=None,
    metavar="N",
    help="parallel compile jobs (default: CPU count)",
)
@click.option("--quiet", "-q", is_flag=True, help="suppress the progress bar")
@click.option("--json", "as_json", is_flag=True)
def compose_cmd(
    system_path: Path,
    toolchain_id: str | None,
    do_build: bool,
    implementation: str,
    opt_level: str | None,
    cflags: tuple[str, ...],
    jobs: int | None,
    quiet: bool,
    as_json: bool,
) -> None:
    def progress(percent: int, label: str) -> None:
        if not as_json and not quiet:
            _render_progress_bar(percent, label)

    try:
        root = util.repo_root(system_path.parent)
        _finish(
            compose_mod.compose(
                root,
                system_path,
                toolchain_id,
                do_build=do_build,
                implementation=implementation,
                progress=progress,
                jobs=jobs,
                build_overrides=_build_overrides(opt_level, cflags),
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
