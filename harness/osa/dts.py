# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-12

"""DTS/DTB hardware inventory.

The first step of a "board tree -> OS" profile is knowing what the board
actually contains.  This module extracts a compact, machine-readable summary
from either:

* a compiled flattened device tree (``.dtb``) -- authoritative, includes
  already expanded;
* a device tree source file (``.dts``) -- best effort, includes are not
  expanded.  Use ``dtc -I dtb -O dts`` to get a self-contained source.

It is intentionally not a full device-tree compiler.  It answers the questions
an OS profile needs: model/compatible, memory, CPUs, chosen bootargs, aliases,
and devices with compatible/reg/status.  The same inventory can be compared
with, or emitted as, a ``platform.yml`` (``--check-platform`` /
``--emit-platform``).
"""

from __future__ import annotations

import copy
import re
import struct
from datetime import date
from pathlib import Path

import yaml

FDT_MAGIC = 0xD00DFEED

STRING_PROPS = {
    "bootargs",
    "compatible",
    "device_type",
    "model",
    "name",
    "status",
    "stdout-path",
    "label",
    "clock-names",
    "pinctrl-names",
    "regulator-name",
    "simple-audio-card,name",
}

CELL_PROPS = {
    "reg",
    "interrupts",
    "interrupt-parent",
    "clocks",
    "resets",
    "phys",
    "pwms",
    "dmas",
    "io-channels",
    "power-domains",
    "assigned-clocks",
    "assigned-clock-rates",
    "phandle",
    "linux,phandle",
    "linux,code",
    "sound-dai",
    "remote-endpoint",
    "clock-frequency",
    "bus-width",
    "max-frequency",
    "#address-cells",
    "#size-cells",
    "#interrupt-cells",
    "#clock-cells",
    "#gpio-cells",
    "#phy-cells",
    "#sound-dai-cells",
}


# ---------------------------------------------------------------------------
# Shared model
# ---------------------------------------------------------------------------


class _Node:
    def __init__(self, name: str, label: str | None = None, pseudo: bool = False):
        self.name = name
        self.label = label
        self.props: dict[str, object] = {}
        self.children: list["_Node"] = []
        self.path = ""
        self.pseudo = pseudo
        self.parent: "_Node | None" = None

    def child(self, name: str) -> "_Node | None":
        for child in self.children:
            if child.name == name:
                return child
        return None


def _as_list(value: object) -> list:
    if value is None:
        return []
    if isinstance(value, list):
        return value
    return [value]


def _compatible_list(value: object) -> list[str]:
    out: list[str] = []
    for item in _as_list(value):
        if isinstance(item, str):
            out.append(item)
    return out


def _reg_numbers(value: object) -> list[int]:
    out: list[int] = []
    for item in _as_list(value):
        if isinstance(item, int):
            out.append(item)
        elif isinstance(item, list):
            out.extend(_reg_numbers(item))
    return out


def _cell_value(value: object, default: int = 2) -> int:
    if isinstance(value, list):
        if not value:
            return default
        value = value[-1]
    if isinstance(value, int):
        return value
    try:
        return int(value)
    except (TypeError, ValueError):
        return default


def _base_size(
    value: object, address_cells: int = 2, size_cells: int = 2
) -> tuple[str | None, str | None]:
    nums = _reg_numbers(value)
    address_cells = max(1, min(_cell_value(address_cells), 2))
    size_cells = max(1, min(_cell_value(size_cells), 2))
    total = address_cells + size_cells
    if len(nums) >= total:
        base = 0
        for cell in nums[:address_cells]:
            base = (base << 32) | cell
        size = 0
        for cell in nums[address_cells:total]:
            size = (size << 32) | cell
        return hex(base), hex(size)
    if len(nums) >= 2:
        return hex(nums[0]), hex(nums[1])
    return None, None


def _category(name: str, compatible: list[str]) -> str:
    text = (name + " " + " ".join(compatible)).lower()
    groups = (
        ("serial", ("uart", "serial", "8250", "dw-apb-uart", "fiq-debugger")),
        ("storage", ("mmc", "sdhci", "sdio", "emmc", "sdmmc", "nand", "flash")),
        ("network", ("ethernet", "gmac", "mdio", "wifi", "wlan", "bluetooth")),
        ("display", ("panel", "edp", "hdmi", "dsi", "vop", "gpu", "display", "backlight")),
        ("audio", ("sound", "codec", "i2s", "pdm", "audio", "spdif")),
        ("usb", ("usb", "dwc3", "ehci", "ohci", "typec", "fusb", "husb")),
        ("input", ("key", "touchpad", "keyboard", "mouse")),
        ("power", ("pmic", "regulator", "rk817", "fan53555", "charger", "battery", "adc")),
        ("interrupt", ("gic", "interrupt-controller", "intc")),
        ("timer", ("timer",)),
        ("bus", ("i2c", "spi", "saradc", "pwm")),
    )
    for category, words in groups:
        if any(word in text for word in words):
            return category
    return "other"


def _walk(node: _Node, path: str = "") -> list[_Node]:
    node.path = path or ("/" if node.name == "/" else "/" + node.name)
    out = [node]
    for child in node.children:
        child.parent = node
        out.extend(_walk(child, node.path.rstrip("/") + "/" + child.name))
    return out


# ---------------------------------------------------------------------------
# DTB reader
# ---------------------------------------------------------------------------


def _looks_like_strings(raw: bytes) -> bool:
    if not raw or raw[-1] != 0:
        return False
    parts = raw.split(b"\0")[:-1]
    if not any(parts):
        return False
    return all(all(32 <= b < 127 or b in (9, 10, 13) for b in part) for part in parts)


def _decode_strings(raw: bytes):
    parts = raw.split(b"\0")
    if parts and parts[-1] == b"":
        parts = parts[:-1]
    values = [part.decode("utf-8", "replace") for part in parts]
    return values[0] if len(values) == 1 else values


def _decode_dtb_prop(name: str, raw: bytes):
    if name in CELL_PROPS:
        if len(raw) >= 4 and len(raw) % 4 == 0:
            values = list(struct.unpack(">%dI" % (len(raw) // 4), raw))
            return values[0] if len(values) == 1 else values
    if name in STRING_PROPS or _looks_like_strings(raw):
        return _decode_strings(raw)
    if len(raw) >= 4 and len(raw) % 4 == 0:
        return list(struct.unpack(">%dI" % (len(raw) // 4), raw))
    return "0x" + raw.hex()


def _parse_dtb(path: Path) -> tuple[_Node, list[str]]:
    data = path.read_bytes()
    if len(data) < 40:
        raise RuntimeError(f"not a DTB (too short): {path}")
    fields = struct.unpack_from(">10I", data, 0)
    magic, _totalsize, off_struct, off_strings, _off_rsvmap, _version, _last_comp, _boot_cpu, _size_strings, size_struct = fields
    if magic != FDT_MAGIC:
        raise RuntimeError(f"not a DTB (magic={magic:#x}): {path}")

    root = _Node("/")
    stack: list[_Node] = []
    pos = off_struct
    end = off_struct + size_struct
    warnings: list[str] = []

    while pos < end:
        token, = struct.unpack_from(">I", data, pos)
        pos += 4
        if token == 1:  # FDT_BEGIN_NODE
            name_end = data.index(b"\0", pos)
            name = data[pos:name_end].decode("utf-8", "replace") or "/"
            pos = (name_end + 4) & ~3
            node = _Node(name)
            if stack:
                stack[-1].children.append(node)
            else:
                root = node
            stack.append(node)
        elif token == 2:  # FDT_END_NODE
            if stack:
                stack.pop()
        elif token == 3:  # FDT_PROP
            if len(data) < pos + 8:
                break
            length, nameoff = struct.unpack_from(">II", data, pos)
            pos += 8
            raw = data[pos:pos + length]
            pos = (pos + length + 3) & ~3
            name_end = data.index(b"\0", off_strings + nameoff)
            pname = data[off_strings + nameoff:name_end].decode("utf-8", "replace")
            if stack:
                stack[-1].props[pname] = _decode_dtb_prop(pname, raw)
        elif token == 4:  # FDT_NOP
            pass
        elif token == 9:  # FDT_END
            break

    if stack:
        warnings.append(f"DTB ended with {len(stack)} open node(s)")
    return root, warnings


# ---------------------------------------------------------------------------
# DTS reader (best effort)
# ---------------------------------------------------------------------------


def _strip_comments(text: str) -> str:
    out: list[str] = []
    i = 0
    n = len(text)
    in_string = False
    while i < n:
        c = text[i]
        if in_string:
            out.append(c)
            if c == "\\" and i + 1 < n:
                out.append(text[i + 1])
                i += 2
                continue
            if c == '"':
                in_string = False
            i += 1
            continue
        if c == '"':
            in_string = True
            out.append(c)
            i += 1
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "/":
            while i < n and text[i] != "\n":
                i += 1
            continue
        if c == "/" and i + 1 < n and text[i + 1] == "*":
            i += 2
            while i + 1 < n and not (text[i] == "*" and text[i + 1] == "/"):
                i += 1
            i += 2
            continue
        out.append(c)
        i += 1
    return "".join(out)


def _preprocess_dts(text: str) -> tuple[str, list[str]]:
    includes: list[str] = []
    kept: list[str] = []
    directive = re.compile(
        r"^\s*#\s*(include|define|undef|if|ifdef|ifndef|else|elif|endif|error|warning|pragma)\b(.*)$"
    )
    for line in text.splitlines():
        match = directive.match(line)
        if match:
            if match.group(1) == "include":
                includes.append(match.group(2).strip())
            continue
        kept.append(line)
    text = _strip_comments("\n".join(kept))
    text = re.sub(r"/dts-v1/\s*;", "", text)
    text = re.sub(r"/plugin/\s*;", "", text)
    text = re.sub(r"/memreserve/\s*[^;]+;", "", text)
    return text, includes


def _tokenize_dts(text: str) -> list[tuple[str, str]]:
    tokens: list[tuple[str, str]] = []
    i = 0
    n = len(text)
    word_chars = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.,+-#@?")
    while i < n:
        c = text[i]
        if c.isspace():
            i += 1
            continue
        if c == '"':
            i += 1
            buf: list[str] = []
            while i < n:
                ch = text[i]
                if ch == "\\" and i + 1 < n:
                    nxt = text[i + 1]
                    buf.append({"n": "\n", "t": "\t", "r": "\r", '"': '"', "\\": "\\"}.get(nxt, nxt))
                    i += 2
                    continue
                if ch == '"':
                    i += 1
                    break
                buf.append(ch)
                i += 1
            tokens.append(("string", "".join(buf)))
            continue
        if c == "<":
            j = text.find(">", i + 1)
            if j < 0:
                j = n - 1
            tokens.append(("cells", text[i + 1:j]))
            i = j + 1
            continue
        if c == "[":
            j = text.find("]", i + 1)
            if j < 0:
                j = n - 1
            tokens.append(("bytes", text[i + 1:j]))
            i = j + 1
            continue
        if c == "&":
            j = i + 1
            while j < n and text[j] in word_chars:
                j += 1
            tokens.append(("ref", text[i + 1:j]))
            i = j
            continue
        if c == "/":
            j = i + 1
            while j < n and text[j] in word_chars:
                j += 1
            if j > i + 1:
                tokens.append(("word", text[i:j]))
                i = j
            else:
                tokens.append(("/", "/"))
                i += 1
            continue
        if c in "{};=,:()":
            tokens.append((c, c))
            i += 1
            continue
        j = i
        while j < n and text[j] in word_chars:
            j += 1
        if j > i:
            tokens.append(("word", text[i:j]))
            i = j
        else:
            i += 1
    return tokens


def _decode_cells(content: str):
    items: list[object] = []
    for match in re.finditer(r"&[A-Za-z0-9_-]+|0x[0-9a-fA-F]+|-?\d+|[A-Za-z_][A-Za-z0-9_.-]*", content):
        text = match.group(0)
        if text.startswith("&"):
            items.append(text)
        elif text.lower().startswith("0x") or text.lstrip("-").isdigit():
            items.append(int(text, 0))
        else:
            items.append(text)
    return items


def _decode_dts_value(tokens: list[tuple[str, str]]):
    parts: list[list[tuple[str, str]]] = []
    current: list[tuple[str, str]] = []
    for token in tokens:
        if token[0] == ",":
            if current:
                parts.append(current)
            current = []
        else:
            current.append(token)
    if current:
        parts.append(current)

    def one(part: list[tuple[str, str]]):
        strings: list[str] = []
        cells: list[object] = []
        refs: list[str] = []
        words: list[str] = []
        for kind, value in part:
            if kind == "string":
                strings.append(value)
            elif kind == "cells":
                cells.extend(_decode_cells(value))
            elif kind == "bytes":
                words.append(value)
            elif kind == "ref":
                refs.append("&" + value)
            elif kind == "word":
                if value not in ("/bits/",):
                    words.append(value)
        if strings:
            return strings[0] if len(strings) == 1 else strings
        if cells:
            return cells
        if refs:
            return refs[0] if len(refs) == 1 else refs
        if words:
            return words[0] if len(words) == 1 else words
        return True

    if len(parts) == 1:
        return one(parts[0])
    return [one(part) for part in parts]


def _parse_block(tokens: list[tuple[str, str]], i: int, node: _Node) -> tuple[int, _Node]:
    # caller points at '{'
    if i < len(tokens) and tokens[i][0] == "{":
        i += 1
    while i < len(tokens):
        kind, value = tokens[i]
        if kind == "}":
            return i + 1, node
        if kind == ";":
            i += 1
            continue
        if kind == "ref" and i + 1 < len(tokens) and tokens[i + 1][0] == "{":
            child = _Node("&" + value, label=value, pseudo=True)
            i, child = _parse_block(tokens, i + 1, child)
            node.children.append(child)
            continue
        if kind != "word":
            i += 1
            continue

        label = None
        if i + 1 < len(tokens) and tokens[i + 1][0] == ":":
            label = value
            i += 2
            if i >= len(tokens):
                break
            kind, value = tokens[i]
            if kind != "word":
                i += 1
                continue

        name = value
        if i + 1 < len(tokens) and tokens[i + 1][0] == "{":
            child = _Node(name, label=label)
            i, child = _parse_block(tokens, i + 1, child)
            node.children.append(child)
            continue

        i += 1
        if i < len(tokens) and tokens[i][0] == "=":
            i += 1
            values: list[tuple[str, str]] = []
            depth = 0
            while i < len(tokens):
                k, v = tokens[i]
                if k == ";" and depth == 0:
                    i += 1
                    break
                if k == "(":
                    depth += 1
                elif k == ")":
                    depth = max(0, depth - 1)
                values.append((k, v))
                i += 1
            node.props[name] = _decode_dts_value(values)
        elif i < len(tokens) and tokens[i][0] == ";":
            node.props[name] = True
            i += 1
        else:
            node.props[name] = True
    return i, node


def _merge_node(target: _Node, fragment: _Node) -> None:
    target.props.update(fragment.props)
    for child in fragment.children:
        existing = target.child(child.name)
        if existing:
            _merge_node(existing, child)
        else:
            target.children.append(child)


def _parse_dts(path: Path) -> tuple[_Node, list[str]]:
    text, includes = _preprocess_dts(path.read_text(encoding="utf-8"))
    tokens = _tokenize_dts(text)
    root = _Node("/")
    i = 0
    if i < len(tokens) and tokens[i][0] == "/":
        i, root = _parse_block(tokens, i + 1, root)
    else:
        while i < len(tokens) and tokens[i][0] != "{":
            i += 1
        i, root = _parse_block(tokens, i, root)

    overrides: list[_Node] = []
    while i < len(tokens):
        kind, value = tokens[i]
        if kind == "ref" and i + 1 < len(tokens) and tokens[i + 1][0] == "{":
            frag = _Node("&" + value, label=value, pseudo=True)
            i, frag = _parse_block(tokens, i + 1, frag)
            overrides.append(frag)
        else:
            i += 1

    all_nodes = _walk(root)
    labels: dict[str, _Node] = {}
    for node in all_nodes:
        if node.label:
            labels[node.label] = node
    unresolved = 0
    for frag in overrides:
        target = labels.get(frag.label or "")
        if target:
            _merge_node(target, frag)
        else:
            unresolved += 1
            root.children.append(frag)
            labels[frag.label or frag.name] = frag

    warnings: list[str] = []
    if includes:
        warnings.append(
            "DTS includes are not expanded: " + ", ".join(includes)
            + " (use a DTB or `dtc -I dtb -O dts` for a complete view)"
        )
    if unresolved:
        warnings.append(f"{unresolved} override(s) target nodes from included DTSI files")
    return root, warnings


# ---------------------------------------------------------------------------
# Summary
# ---------------------------------------------------------------------------


def _node_summary(node: _Node) -> dict:
    compatible = _compatible_list(node.props.get("compatible"))
    category = _category(node.name, compatible)
    parent = node.parent
    address_cells = (parent.props.get("#address-cells") if parent else None) or 2
    size_cells = (parent.props.get("#size-cells") if parent else None) or 2
    base, size = _base_size(node.props.get("reg"), address_cells, size_cells)
    item = {
        "path": node.path,
        "name": node.name,
        "category": category,
        "compatible": compatible,
        "status": node.props.get("status") if isinstance(node.props.get("status"), str) else None,
        "reg": _as_list(node.props.get("reg")),
        "base": base,
        "size": size,
        "interrupts": _as_list(node.props.get("interrupts")),
    }
    if node.pseudo:
        item["unresolved"] = True
        item["note"] = "reg/compatible may live in the included DTSI"
    return item


def summarize(path: str | Path) -> dict:
    path = Path(path).resolve()
    if not path.is_file():
        raise RuntimeError(f"file not found: {path}")
    raw = path.read_bytes()
    warnings: list[str] = []
    if raw[:4] == struct.pack(">I", FDT_MAGIC):
        fmt = "dtb"
        root, parse_warnings = _parse_dtb(path)
    else:
        fmt = "dts"
        root, parse_warnings = _parse_dts(path)
    warnings.extend(parse_warnings)
    nodes = _walk(root)

    model = root.props.get("model")
    compatible = _compatible_list(root.props.get("compatible"))
    chosen_node = root.child("chosen")
    aliases_node = root.child("aliases")
    chosen = dict(chosen_node.props) if chosen_node else {}
    aliases = dict(aliases_node.props) if aliases_node else {}

    memory: list[dict] = []
    cpus: list[dict] = []
    devices: list[dict] = []
    seen: set[tuple[str, str]] = set()

    for node in nodes:
        if node is root or node.name in ("chosen", "aliases"):
            continue
        compatible_list = _compatible_list(node.props.get("compatible"))
        category = _category(node.name, compatible_list)
        if node.name.startswith("memory") or "memory" in compatible_list:
            parent = node.parent
            address_cells = (parent.props.get("#address-cells") if parent else None) or 2
            size_cells = (parent.props.get("#size-cells") if parent else None) or 2
            base, size = _base_size(node.props.get("reg"), address_cells, size_cells)
            memory.append({
                "path": node.path,
                "reg": _as_list(node.props.get("reg")),
                "base": base,
                "size": size,
            })
            continue
        if node.name == "cpus" or re.match(r"cpu@[0-9a-fA-F]+$", node.name):
            if node.name == "cpus":
                cpus.append({
                    "path": node.path,
                    "address_cells": node.props.get("#address-cells"),
                    "size_cells": node.props.get("#size-cells"),
                })
            else:
                cpus.append(_node_summary(node))
            continue
        if "pinctrl" in node.path or "pinctrl" in node.name:
            continue
        if node.name == "regulator-state-mem":
            continue
        if node.name.startswith("simple-audio-card,"):
            continue
        if not (compatible_list or node.pseudo or category != "other"):
            continue
        key = (node.path, ",".join(compatible_list))
        if key in seen:
            continue
        seen.add(key)
        devices.append(_node_summary(node))

    if not memory:
        warnings.append("no /memory node in this view; RAM size must come from DTSI, DTB or board docs")
    if not cpus:
        warnings.append("no /cpus in this view; CPU model/count must come from DTSI, DTB or board docs")
    if not model:
        warnings.append("no /model property")
    if not compatible:
        warnings.append("no /compatible property")

    categories: dict[str, int] = {}
    for device in devices:
        categories[device["category"]] = categories.get(device["category"], 0) + 1

    return {
        "source": str(path),
        "format": fmt,
        "model": model,
        "compatible": compatible,
        "chosen": chosen,
        "aliases": aliases,
        "memory": memory,
        "cpus": cpus,
        "devices": devices,
        "counts": {
            "nodes": len(nodes),
            "devices": len(devices),
            "categories": categories,
            "warnings": len(warnings),
        },
        "warnings": warnings,
    }


def render_summary(info: dict) -> str:
    lines: list[str] = []
    lines.append(f"{info['source']}  ({info['format']})")
    lines.append(f"model      {info.get('model') or '-'}")
    compat = ", ".join(info.get("compatible") or []) or "-"
    lines.append(f"compatible {compat}")
    chosen = info.get("chosen") or {}
    if chosen:
        bits = []
        for key in ("bootargs", "stdout-path"):
            if key in chosen:
                bits.append(f"{key}={chosen[key]}")
        if bits:
            lines.append("chosen     " + "  ".join(bits))
    aliases = info.get("aliases") or {}
    if aliases:
        bits = " ".join(f"{key}={_scalar(value)}" for key, value in sorted(aliases.items()))
        lines.append("aliases    " + bits)

    memory = info.get("memory") or []
    if memory:
        lines.append("")
        lines.append("memory")
        for item in memory:
            lines.append(
                f"  {item['path']}  base={item.get('base') or '?'} size={item.get('size') or '?'}"
            )

    cpus = info.get("cpus") or []
    if cpus:
        lines.append("")
        lines.append("cpus")
        for item in cpus:
            if "compatible" in item:
                lines.append(
                    f"  {item['path']}  {', '.join(item.get('compatible') or [])}"
                )
            else:
                lines.append(
                    f"  /cpus  #address-cells={_scalar(item.get('address_cells'))} "
                    f"#size-cells={_scalar(item.get('size_cells'))}"
                )

    devices = info.get("devices") or []
    by_category: dict[str, list[dict]] = {}
    for device in devices:
        by_category.setdefault(device["category"], []).append(device)
    order = [
        "serial", "storage", "network", "display", "audio", "usb",
        "power", "input", "interrupt", "timer", "bus", "other",
    ]
    for category in order:
        items = by_category.get(category) or []
        if not items:
            continue
        lines.append("")
        lines.append(category)
        for item in items:
            bits = [item["path"]]
            if item.get("compatible"):
                bits.append(",".join(item["compatible"]))
            if item.get("base"):
                bits.append(f"base={item['base']}")
            if item.get("size"):
                bits.append(f"size={item['size']}")
            if item.get("status") and item["status"] != "okay":
                bits.append(f"status={item['status']}")
            if item.get("unresolved"):
                bits.append("from-include")
            lines.append("  " + "  ".join(bits))

    warnings = info.get("warnings") or []
    if warnings:
        lines.append("")
        lines.append("warnings")
        for warning in warnings:
            lines.append("  - " + warning)
    return "\n".join(lines)


def _scalar(value) -> str:
    if isinstance(value, list):
        return ",".join(str(item) for item in value)
    if value is None:
        return "-"
    return str(value)


# ---------------------------------------------------------------------------
# Platform generation / comparison
# ---------------------------------------------------------------------------

PLATFORM_AUTHOR = "evilbinary <rootntsd@gmail.com>"

DRIVER_HINTS = (
    (("arm,gic-v3",), "gic-v3"),
    (("arm,gic-400", "arm,cortex-a15-gic", "arm,cortex-a9-gic"), "gic-v2"),
    (("arm,pl011",), "uart-pl011"),
    (("snps,dw-apb-uart", "rockchip,rk3568-uart", "ns16550a", "8250"), "uart-dw-apb"),
    (("rockchip,rk3568-dwcmshc", "rockchip,rk3568-sdhci"), "sdhci-rk3568"),
)


def _int_value(value) -> int | None:
    if isinstance(value, bool):
        return None
    if isinstance(value, int):
        return value
    if isinstance(value, str):
        try:
            return int(value, 0)
        except ValueError:
            return None
    return None


def _human_size(value: int) -> str:
    units = (("GiB", 1024 ** 3), ("MiB", 1024 ** 2), ("KiB", 1024))
    for suffix, scale in units:
        if value and value % scale == 0:
            return f"{value // scale}{suffix}"
    return f"{value}B"


def _memory_info(info: dict) -> dict | None:
    regions = []
    total = 0
    for item in info.get("memory") or []:
        base = _int_value(item.get("base"))
        size = _int_value(item.get("size"))
        if not size:
            continue
        regions.append({"base": hex(base) if base is not None else None, "size": hex(size)})
        total += size
    if not regions:
        return None
    result = {"default": _human_size(total), "regions": regions}
    if len(regions) == 1 and regions[0]["base"]:
        result["base"] = regions[0]["base"]
    return result


def _cpu_info(info: dict) -> dict | None:
    cpus = [item for item in info.get("cpus") or [] if item.get("compatible")]
    if not cpus:
        return None
    model = None
    for item in cpus:
        for compat in item.get("compatible") or []:
            if "cortex-" in compat and not compat.startswith("arm,armv8"):
                model = compat.split(",", 1)[-1]
                break
        if model:
            break
    if model is None:
        model = (cpus[0].get("compatible") or ["cpu"])[0].split(",", 1)[-1]
    result = {"model": model, "cores": len(cpus)}
    if len(cpus) > 1:
        result["smp"] = True
    return result


def _infer_arch(info: dict) -> str | None:
    text = " ".join(info.get("compatible") or []) + " " + str(info.get("model") or "")
    text = text.lower()
    if "riscv" in text:
        return "riscv64"
    if any(word in text for word in ("rockchip,rk3", "arm,", "cortex-", "raspberrypi")):
        return "arm64"
    if any(word in text for word in ("x86", "intel,")):
        return "x86_64"
    return None


def _infer_firmware(info: dict) -> str:
    text = " ".join(info.get("compatible") or []).lower()
    if "rockchip,rk3" in text:
        return "uboot"
    return "baremetal"


def _infer_boot(info: dict) -> str | None:
    text = " ".join(info.get("compatible") or []).lower()
    if "rockchip,rk3568" in text:
        return "boot-rk3568"
    return None


def _is_enabled(device: dict) -> bool:
    status = device.get("status")
    return status in (None, "okay", "ok")


def _driver_hint(device: dict, soc: str = "") -> str | None:
    compat = " ".join(device.get("compatible") or []).lower()
    if "arm,armv8-timer" in compat:
        if "rockchip,rk3568" in soc:
            return "timer-arm-generic-rk3568"
        return "timer-arm-generic"
    for needles, driver in DRIVER_HINTS:
        if any(needle in compat for needle in needles):
            return driver
    return None


def _device_match(device: dict) -> str | None:
    base = _int_value(device.get("base"))
    if base is not None:
        return f"mmio:{hex(base)}"
    compatible = device.get("compatible") or []
    if compatible:
        return f"dt:{compatible[0]}"
    return None


def _entry_matches(entry: dict, device: dict) -> bool:
    match = str(entry.get("match") or "")
    if match.startswith("mmio:"):
        entry_base = _int_value(match.split(":", 1)[1])
        device_base = _int_value(device.get("base"))
        return entry_base is not None and entry_base == device_base
    if match.startswith("dt:"):
        want = match.split(":", 1)[1]
        return want in (device.get("compatible") or []) or want == device.get("name")
    return False


def _platform_candidates(info: dict) -> list[dict]:
    out = []
    for device in info.get("devices") or []:
        if not _is_enabled(device):
            continue
        if device.get("category") == "other":
            continue
        if not device.get("compatible") and not device.get("base"):
            continue
        out.append(device)
    return out


def compare_platform(info: dict, platform: dict) -> dict:
    entries = platform.get("devices") or []
    candidates = _platform_candidates(info)
    soc = " ".join(info.get("compatible") or []).lower()
    matched_entries: set[int] = set()
    matched_devices = 0
    missing: list[dict] = []
    driver_gaps: list[dict] = []

    for device in candidates:
        hit = None
        for index, entry in enumerate(entries):
            if _entry_matches(entry, device):
                hit = index
                break
        if hit is None:
            # DT-only board nodes (regulators, panels, ...) are often not
            # modelled as platform devices.  Flag resolved MMIO nodes and
            # nodes with a known driver hint, not every overlay leaf.
            if device.get("base") or _driver_hint(device, soc):
                missing.append(device)
            continue
        matched_devices += 1
        matched_entries.add(hit)
        hint = _driver_hint(device, soc)
        if hint and not entries[hit].get("driver"):
            driver_gaps.append({"device": device, "driver": hint})

    platform_only = [
        entry for index, entry in enumerate(entries) if index not in matched_entries
    ]
    partial = any(device.get("unresolved") for device in info.get("devices") or [])
    if not partial:
        partial = any(
            "includes are not expanded" in warning
            for warning in info.get("warnings") or []
        )

    return {
        "dts_devices": len(candidates),
        "platform_devices": len(entries),
        "matched": matched_devices,
        "missing_in_platform": missing,
        "platform_only": platform_only,
        "driver_gaps": driver_gaps,
        "partial": partial,
    }


def build_platform(
    info: dict,
    *,
    platform_id: str | None = None,
    base: dict | None = None,
    boot: str | None = None,
    firmware: str | None = None,
    arch: str | None = None,
) -> dict:
    if base:
        doc = copy.deepcopy(base)
    else:
        resolved_arch = arch or _infer_arch(info)
        resolved_boot = boot or _infer_boot(info)
        if not platform_id:
            raise RuntimeError("--id is required when emitting a platform without --base")
        if not resolved_arch:
            raise RuntimeError("cannot infer arch from this tree; pass --arch")
        if not resolved_boot:
            raise RuntimeError("cannot infer boot component from this tree; pass --boot")
        model = info.get("model") or ", ".join(info.get("compatible") or []) or platform_id
        doc = {
            "apiVersion": "osa/v0",
            "kind": "Platform",
            "id": platform_id,
            "version": "0.1.0",
            "description": f"{model} platform generated from {info.get('source')}",
            "author": PLATFORM_AUTHOR,
            "license": "Apache-2.0",
            "arch": resolved_arch,
            "firmware": firmware or _infer_firmware(info),
            "boot": resolved_boot,
            "acpi": False,
            "dtb": True,
            "devices": [],
        }

    if platform_id:
        doc["id"] = platform_id
    if boot:
        doc["boot"] = boot
    if firmware:
        doc["firmware"] = firmware
    if arch:
        doc["arch"] = arch
    doc.setdefault("author", PLATFORM_AUTHOR)
    doc.setdefault("license", "Apache-2.0")
    doc.setdefault("version", "0.1.0")

    entries = doc.setdefault("devices", [])
    soc = " ".join(info.get("compatible") or []).lower()
    for device in _platform_candidates(info):
        hint = _driver_hint(device, soc)
        if not device.get("base") and not hint:
            # Keep manual DT-only entries; a generated platform needs either
            # a concrete MMIO node or a device we know how to drive.
            continue
        match = _device_match(device)
        if not match:
            continue
        index = next(
            (i for i, entry in enumerate(entries) if _entry_matches(entry, device)),
            None,
        )
        if index is not None:
            if hint and not entries[index].get("driver"):
                entries[index]["driver"] = hint
            continue
        note = device.get("name") or match
        compatible = device.get("compatible") or []
        if compatible:
            note += " (" + ", ".join(compatible) + ")"
        item = {"match": match}
        if hint:
            item["driver"] = hint
        item["note"] = note
        entries.append(item)

    if not doc.get("memory"):
        memory = _memory_info(info)
        if memory:
            doc["memory"] = memory
    if not doc.get("cpu"):
        cpu = _cpu_info(info)
        if cpu:
            doc["cpu"] = cpu
    return doc


def render_platform_report(report: dict) -> str:
    lines = [
        "platform check: "
        f"{report['matched']} matched, "
        f"{len(report['missing_in_platform'])} dts-only, "
        f"{len(report['platform_only'])} platform-only, "
        f"{len(report['driver_gaps'])} driver gap(s)"
    ]
    missing = report.get("missing_in_platform") or []
    if missing:
        lines.append("  dts only:")
        seen: set[str] = set()
        for device in missing:
            match = _device_match(device) or device.get("path")
            if match in seen:
                continue
            seen.add(match)
            lines.append(f"    + {match}  {device.get('path')}")
    platform_only = report.get("platform_only") or []
    if platform_only and report.get("partial"):
        lines.append(
            f"  platform only: {len(platform_only)} unverified "
            "(DTS includes are not expanded)"
        )
    elif platform_only:
        lines.append("  platform only:")
        for entry in platform_only:
            lines.append(f"    - {entry.get('match')}")
    gaps = report.get("driver_gaps") or []
    if gaps:
        lines.append("  driver gaps:")
        for gap in gaps:
            device = gap["device"]
            lines.append(
                f"    ! {_device_match(device) or device.get('path')} -> {gap['driver']}"
            )
    return "\n".join(lines)


def write_platform(path: str | Path, platform: dict) -> Path:
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    header = (
        "# OS-Anything\n"
        "# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>\n"
        "# SPDX-License-Identifier: Apache-2.0\n"
        f"# Date: {date.today().isoformat()}\n\n"
    )
    path.write_text(
        header + yaml.safe_dump(platform, sort_keys=False, allow_unicode=True),
        encoding="utf-8",
    )
    return path
