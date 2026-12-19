# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-17
#
# Render a terminal-style preview PNG from captured verify/serial logs.
# Pillow is optional: when unavailable callers skip screenshot generation and
# keep the text result sidecars.

from __future__ import annotations

import re
from pathlib import Path

ANSI_RE = re.compile(r"\x1b\[[0-9;?=]*[ -/]*[@-~]")
CONTROL_RE = re.compile(r"[\x00-\x08\x0b-\x1f\x7f]")

PREVIEW_FILENAMES = (
    "preview.png",
    "preview.jpg",
    "preview.jpeg",
    "preview.webp",
    "cover.png",
    "cover.jpg",
    "cover.jpeg",
    "cover.webp",
)


def _explicit_preview_values(meta: dict) -> list[str]:
    values: list[str] = []
    for key in ("preview", "previews"):
        raw = meta.get(key)
        if isinstance(raw, str):
            text = raw.strip()
            if text:
                values.append(text)
        elif isinstance(raw, (list, tuple)):
            for item in raw:
                if isinstance(item, str) and item.strip():
                    values.append(item.strip())
    return values


def existing_profile_preview(profile_dir: Path, system: dict) -> bool:
    meta = system.get("metadata") or {}
    for explicit in _explicit_preview_values(meta):
        if explicit.lower().startswith(("http://", "https://")):
            return True
        rel = Path(explicit.replace("\\", "/"))
        if not rel.is_absolute() and ".." not in rel.parts:
            if (Path(profile_dir) / rel).is_file():
                return True
    base = Path(profile_dir)
    if any((base / name).is_file() for name in PREVIEW_FILENAMES):
        return True
    if base.is_dir():
        for child in base.iterdir():
            if child.is_file() and child.name.lower().startswith(
                ("preview", "cover", "screenshot")
            ) and child.suffix.lower() in (".png", ".jpg", ".jpeg", ".webp"):
                return True
        previews_dir = base / "previews"
        if previews_dir.is_dir():
            if any(
                child.is_file()
                and child.suffix.lower() in (".png", ".jpg", ".jpeg", ".webp")
                for child in previews_dir.iterdir()
            ):
                return True
    return False


def preview_target_path(profile_dir: Path, system: dict) -> Path:
    meta = system.get("metadata") or {}
    for explicit in _explicit_preview_values(meta):
        if explicit.lower().startswith(("http://", "https://")):
            continue
        rel = Path(explicit.replace("\\", "/"))
        if not rel.is_absolute() and ".." not in rel.parts:
            return Path(profile_dir) / rel
    return Path(profile_dir) / "preview.png"


def build_sim_preview_log(
    name: str, version: str, verify_data: dict, summary: str
) -> str:
    components = verify_data.get("components") or {}
    lines = [
        "   ____  _____     _    ",
        "  / __ \\/ ____|   / \\   ",
        " | |  | | (___   / _ \\  ",
        " | |__| |\\___ \\ / ___ \\ ",
        "  \\____/|_____//_/   \\_\\",
        "",
        f"OS-Anything {version}",
        f"system   {name}",
        "board    Host simulation",
        "cpu      native",
        "platform host",
        "",
        "$ sim.exe list",
    ]
    for key in sorted(components):
        component = components.get(key) or {}
        lines.append(f"{key:<8} {component.get('component', '')}")
    lines.append("")
    lines.append("$ osa verify-system")
    for key in sorted(components):
        component = components.get(key) or {}
        for suite in component.get("suites") or []:
            metrics = suite.get("metrics") or {}
            if "tasks" in metrics:
                detail = (
                    f"tasks={metrics.get('tasks')} "
                    f"completed={metrics.get('completed')} "
                    f"makespan={metrics.get('makespan')} "
                    f"throughput={metrics.get('throughput')} "
                    f"fairness={metrics.get('fairness')}"
                )
            elif "pages" in metrics:
                detail = (
                    f"pages={metrics.get('pages')} "
                    f"frames={metrics.get('frames')} "
                    f"accesses={metrics.get('accesses')} "
                    f"hits={metrics.get('hits')} "
                    f"faults={metrics.get('faults')} "
                    f"fault_rate={metrics.get('fault_rate')}"
                )
            else:
                detail = " ".join(
                    f"{metric}={value}" for metric, value in metrics.items()
                )
            state = "ok" if suite.get("ok") else "FAIL"
            lines.append(f"[{key}] {suite.get('id', '')} {state} {detail}")
    lines.append("")
    if summary:
        lines.append(summary)
    return "\n".join(lines) + "\n"


def previewable_system(system: dict) -> bool:
    target = str(system.get("target") or "")
    verify_cfg = system.get("verify") or {}
    return (
        target == "qemu"
        and verify_cfg.get("kind") == "image"
        or target == "host"
        and verify_cfg.get("kind") == "sim"
    )


def capture_system_preview(
    system_path: Path,
    system: dict,
    verify_data: dict,
    *,
    verify_ok: bool,
    force: bool = False,
) -> Path | None:
    if not previewable_system(system) or not verify_data:
        return None
    profile_dir = Path(system_path).parent
    if not force and existing_profile_preview(profile_dir, system):
        return None
    meta = system.get("metadata") or {}
    name = str(meta.get("name") or profile_dir.name)
    version = str(meta.get("version") or "0.0.0")
    target = str(system.get("target") or "")
    verify_cfg = system.get("verify") or {}
    footer_left = None
    expect = 0
    missing = 0
    if target == "qemu" and verify_cfg.get("kind") == "image":
        log_file = verify_data.get("log")
        log_text = ""
        if log_file and Path(str(log_file)).is_file():
            try:
                log_text = Path(str(log_file)).read_text(encoding="utf-8")
            except OSError:
                log_text = ""
        expect = len(verify_cfg.get("expect") or [])
        missing_raw = verify_data.get("missing") or []
        missing = (
            len(missing_raw)
            if isinstance(missing_raw, list)
            else int(missing_raw or 0)
        )
    else:
        summary = str(verify_data.get("summary") or "")
        log_text = build_sim_preview_log(name, version, verify_data, summary)
        footer_left = ("✓ " if verify_ok else "! ") + summary
    output = preview_target_path(profile_dir, system)
    ok = render_terminal_screenshot(
        name,
        log_text,
        output,
        expect=expect,
        missing=missing,
        ok=verify_ok,
        footer_left=footer_left,
    )
    return output if ok else None


def _clean_lines(text: str) -> list[str]:
    text = ANSI_RE.sub("", text)
    text = CONTROL_RE.sub("", text)
    return [line.rstrip("\r\n") for line in text.splitlines()]


def _header_and_body(lines: list[str]) -> tuple[list[str], list[str]]:
    header: list[str] = []
    banner_start = None
    for index, line in enumerate(lines):
        if "____" in line and "_____" in line:
            banner_start = index
            break
    if banner_start is not None:
        header.extend(
            line.rstrip() for line in lines[banner_start:banner_start + 5]
        )
    metadata_prefixes = (
        "OS-Anything ",
        "system   ",
        "board    ",
        "firmware ",
        "cpu      ",
        "memory   ",
        "timer    ",
        "platform ",
    )
    added = set()
    body_start = 0
    for index, line in enumerate(lines):
        matched = False
        for prefix in metadata_prefixes:
            if line.startswith(prefix):
                matched = True
                if prefix not in added:
                    header.append(line.rstrip())
                    added.add(prefix)
                break
        if matched:
            body_start = index + 1
    return header, lines[body_start:]


def _wrap_line(line: str, width: int = 140) -> list[str]:
    if len(line) <= width:
        return [line]
    wrapped: list[str] = []
    remaining = line
    while len(remaining) > width:
        cut = width
        split = max(remaining.rfind(" ", 0, cut), remaining.rfind(",", 0, cut))
        if split > width // 2:
            cut = split + 1
        wrapped.append(remaining[:cut])
        remaining = "  " + remaining[cut:].lstrip()
    wrapped.append(remaining)
    return wrapped


def _select_lines(lines: list[str], max_lines: int = 33) -> list[str]:
    header, body = _header_and_body(lines)
    body = [line.rstrip() for line in body if line.strip()]
    budget = max(1, max_lines - len(header))
    if len(body) <= budget:
        selected = body
    else:
        first = max(1, budget // 3)
        last = budget - first - 1
        selected = body[:first] + ["…"] + body[-last:]
    wrapped: list[str] = []
    for line in (header + selected):
        wrapped.extend(_wrap_line(line))
    return wrapped[:max_lines]


def _line_color(line: str) -> str:
    if line == "…":
        return "#64748b"
    if line.startswith("oa>"):
        return "#67e8f9"
    if line.startswith(("[sh]", "[console]", "[init]", "[clock]")):
        return "#86efac"
    if line.startswith("[xiaoai]"):
        return "#f9a8d4"
    if line.startswith("[worker]"):
        return "#c4b5fd"
    if line.startswith("[oa]"):
        return "#93c5fd"
    if line.startswith("{"):
        return "#fde68a"
    if line.startswith(
        (
            "system",
            "board",
            "cpu",
            "platform",
            "memory",
            "timer",
            "project",
            "author",
            "firmware",
        )
    ):
        return "#b8c6e6"
    return "#d7e2f7"


def _title_suffix(lines: list[str]) -> str:
    platform = ""
    board = ""
    for line in lines:
        if line.startswith("platform "):
            platform = line.strip()
        elif line.startswith("board    "):
            board = line.strip()
    if "x86_64" in board or "q35" in platform:
        return "QEMU q35 x86_64"
    if "x86" in board.lower() or "i440fx" in board or "x86-qemu" in platform:
        return "QEMU pc x86"
    if "QEMU" in board or "qemu" in platform:
        return "QEMU virt aarch64"
    if "Host" in board or platform.lower().endswith("host"):
        return "Host simulation"
    return "OS-Anything"


def _find_font_optional(ImageFont, candidates: list[str], size: int):
    for candidate in candidates:
        try:
            return ImageFont.truetype(candidate, size)
        except Exception:
            continue
    return None


def _find_font(ImageFont, candidates: list[str], size: int):
    return _find_font_optional(ImageFont, candidates, size) or ImageFont.load_default()


def render_terminal_screenshot(
    system: str,
    log_text: str,
    output: Path,
    *,
    expect: int = 0,
    missing: int = 0,
    ok: bool = True,
    footer_left: str | None = None,
    max_lines: int = 33,
) -> bool:
    try:
        from PIL import Image, ImageDraw, ImageFont
    except Exception:
        return False

    output = Path(output)
    lines = _clean_lines(log_text)
    selected = _select_lines(lines, max_lines=max_lines)
    if not selected:
        return False

    width, height = 1600, 800
    canvas = Image.new("RGB", (width, height), "#0b1120")
    draw = ImageDraw.Draw(canvas)
    draw.rectangle([0, 0, width, 48], fill="#131c2f")
    draw.line([(0, 48), (width, 48)], fill="#25314a", width=1)
    for x, color in ((28, "#ff5f57"), (52, "#febc2e"), (76, "#28c840")):
        draw.ellipse([x - 7, 17, x + 7, 31], fill=color)

    ui_bold = _find_font(
        ImageFont,
        [
            "C:/Windows/Fonts/segoeuib.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
        ],
        16,
    )
    ui = _find_font(
        ImageFont,
        [
            "C:/Windows/Fonts/segoeui.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/System/Library/Fonts/Helvetica.ttc",
        ],
        16,
    )
    has_cjk = any(ord(ch) >= 0x2E80 for line in selected for ch in line)
    mono_candidates = [
        "C:/Windows/Fonts/CascadiaMono.ttf",
        "C:/Windows/Fonts/consola.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/System/Library/Fonts/Menlo.ttc",
    ]
    title = f"{system} — OS-Anything · {_title_suffix(lines)}"
    title_width = draw.textlength(title, font=ui_bold)
    draw.text(
        ((width - title_width) / 2, 14),
        title,
        font=ui_bold,
        fill="#c7d5f2",
    )

    max_len = max((len(line) for line in selected), default=1)
    font_size = max(11, min(14, int(1500 / (0.61 * max_len + 1))))
    mono = _find_font(ImageFont, mono_candidates, font_size)
    cjk = None
    if has_cjk:
        cjk = _find_font_optional(
            ImageFont,
            [
                "C:/Windows/Fonts/msyh.ttc",
                "C:/Windows/Fonts/simhei.ttf",
                "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
                "/System/Library/Fonts/PingFang.ttc",
            ],
            font_size,
        )
    x0, y0, line_h = 34, 62, 20
    for index, line in enumerate(selected):
        color = "#7dd3fc" if index < 5 else _line_color(line)
        y = y0 + index * line_h
        if cjk is None:
            draw.text((x0, y), line, font=mono, fill=color)
        else:
            # Keep ASCII runs in the monospace font so box drawing and
            # column alignment stay intact, rendering CJK runs via fallback.
            x = x0
            run = ""
            run_cjk = False
            for ch in line:
                is_cjk = ord(ch) >= 0x2E80
                if run and is_cjk != run_cjk:
                    font = cjk if run_cjk else mono
                    draw.text((x, y), run, font=font, fill=color)
                    x += draw.textlength(run, font=font)
                    run = ""
                run_cjk = is_cjk
                run += ch
            if run:
                font = cjk if run_cjk else mono
                draw.text((x, y), run, font=font, fill=color)
        if line.startswith("oa>"):
            tx = x0 + draw.textlength(line, font=mono)
            draw.rectangle([tx + 2, y + 3, tx + 10, y + 15], fill="#67e8f9")

    draw.rectangle([0, 770, width, height], fill="#0f1a2e")
    draw.line([(0, 770), (width, 770)], fill="#25314a", width=1)
    if ok:
        left = (
            footer_left
            if footer_left is not None
            else f"✓ verify-image: {expect}/{expect} expectations passed"
        )
        left_color = "#6ee7b7"
    else:
        left = (
            footer_left
            if footer_left is not None
            else (
                f"! verify-image: {expect - missing}/{expect} "
                f"expectations ({missing} missing)"
            )
        )
        left_color = "#fbbf24"
    draw.text((34, 780), left, font=ui, fill=left_color)
    right = f"OS-Anything Hub · {system}"
    right_width = draw.textlength(right, font=ui)
    draw.text((width - 34 - right_width, 780), right, font=ui, fill="#8fa3c7")

    output.parent.mkdir(parents=True, exist_ok=True)
    canvas.save(output, format="PNG", optimize=True)
    return True
