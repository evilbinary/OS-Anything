# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20
#
# Legacy U-Boot script image (mkimage -T script) encoder shared by firmware
# image assembly and the Allwinner FEL flash backend.

from __future__ import annotations

import struct
import zlib

IH_MAGIC = 0x27051956
IH_OS_LINUX = 5
IH_ARCH_ARM = 2
IH_TYPE_SCRIPT = 6
IH_COMP_NONE = 0


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def make_script_image(
    script: str | bytes,
    *,
    timestamp: int = 0,
    name: str = "",
) -> bytes:
    """Encode text as a U-Boot legacy multi-image script (boot.scr)."""
    text = script.encode("utf-8") if isinstance(script, str) else bytes(script)
    if not text:
        raise ValueError("U-Boot script is empty")
    # Script payload: big-endian length, zero terminator, then script text.
    payload = struct.pack(">II", len(text), 0) + text
    header = bytearray(64)
    struct.pack_into(
        ">IIIIIII",
        header,
        0,
        IH_MAGIC,
        0,
        timestamp & 0xFFFFFFFF,
        len(payload),
        0,
        0,
        crc32(payload),
    )
    header[28] = IH_OS_LINUX
    header[29] = IH_ARCH_ARM
    header[30] = IH_TYPE_SCRIPT
    header[31] = IH_COMP_NONE
    raw_name = name.encode("ascii", "replace")[:32]
    header[32 : 32 + len(raw_name)] = raw_name
    struct.pack_into(">I", header, 4, crc32(bytes(header)))
    return bytes(header) + payload
