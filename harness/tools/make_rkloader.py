#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
#
# Rebuild components/boot/boot-luckfox-pico-mini/assets/rkloader.img from
# Luckfox SDK rkbin files.  See assets/README.md for the patch description.

from __future__ import annotations

import argparse
import hashlib
import struct
from datetime import datetime
from pathlib import Path

EXPECTED_DDR_SHA256 = "7e0bc21a84a00859aab9884e1a829fbade2f54650d088e8e019345248ad87f55"
EXPECTED_USBPLUG_SHA256 = "e066d3dc8946a99f44587a348dda4f54521a79986daba3b136d1f2f9eb9c48a4"
EXPECTED_SPL_SHA256 = "b7ec278a6fbc5dcb244ad5898526fe56b8b14f9a61a078638ad430844116415c"
EXPECTED_OUTPUT_SHA256 = "59c9bc600016ffd2c37922cd1f7fc26aba613fdec9101a3990f821f920075526"

# 92-byte Thumb hook written over the old printf string area at 0x2d40.
# It configures SDMMC0 pinmux/pull/drive and ungates the SDMMC clocks, then
# restores r0, executes the displaced function prologue (stmdb sp!, {...}) and
# branches back to the original function body at 0x88dc.
HOOK = bytes.fromhex(
    "01b40d480d4901600d4941600d480e4901600e480e49016041608160c160"
    "0d480d49016038210906c0f8001501bc2de9f04705f0b3bd00bf"
    "408055ff1011f0ff1111ffffe08155ff5455fcff008155ff0707ffff"
    "04433bff0040007f"
)
assert len(HOOK) == 92


def patch_usbplug(usbplug: bytes) -> bytes:
    if len(usbplug) != 51140:
        raise ValueError(f"unexpected usbplug size: {len(usbplug)}")
    if usbplug[0x614:0x616] != bytes.fromhex("0120"):
        raise ValueError("unexpected bytes at usbplug 0x614 (expected 01 20)")
    if usbplug[0x88D8:0x88DC] != bytes.fromhex("2de9f047"):
        raise ValueError("unexpected bytes at usbplug 0x88d8 (expected 2d e9 f0 47)")
    if usbplug[0xC6F8] != 0x02:
        raise ValueError("unexpected byte at usbplug 0xc6f8 (expected 02)")
    if not usbplug[0x2D40:0x2D50].startswith(b"r: LBA=%x"):
        raise ValueError("unexpected string area at usbplug 0x2d40")

    patched = bytearray(usbplug)
    # 1) function stub: movs r0,#1; bx lr -> movs r0,#0; bx lr
    patched[0x614:0x616] = bytes.fromhex("0020")
    # 2) replace function prologue with Thumb branch to hook at 0x2d40
    patched[0x88D8:0x88DC] = bytes.fromhex("faf732ba")  # b.w 0x2d40
    # 3) descriptor table byte: 0x02 -> 0x00
    patched[0xC6F8] = 0x00
    # 4) Thumb SDMMC0 pinmux/pull/drive/CRU init hook (includes the displaced
    #    prologue and branch back to 0x88dc)
    patched[0x2D40 : 0x2D40 + len(HOOK)] = HOOK
    return bytes(patched)


def align(value: int, alignment: int = 2048) -> int:
    return (value + alignment - 1) // alignment * alignment


def crc_rockchip(data: bytes) -> int:
    """CRC-32 (poly 0x04c10db7, MSB-first, init 0) used by RKBOOT."""
    acc = 0
    for byte in data:
        acc ^= byte << 24
        for _ in range(8):
            if acc & 0x80000000:
                acc = ((acc << 1) & 0xFFFFFFFF) ^ 0x04C10DB7
            else:
                acc = (acc << 1) & 0xFFFFFFFF
    return acc


def build_rkloader(ddr: bytes, usbplug: bytes, spl: bytes, timestamp: datetime) -> bytes:
    patched_usbplug = patch_usbplug(usbplug)
    entries = [
        (1, "rk1106_ddr_924MHz_v1", ddr, 1),
        (2, "rk1106_usbplug_v1.06", patched_usbplug, 0),
        (4, "FlashData", ddr, 0),
        (4, "FlashBoot", spl, 0),
    ]
    header_size = 102
    entry_size = 57
    data_offset = header_size + len(entries) * entry_size
    entry_blob = bytearray()
    payload = bytearray()
    for entry_type, name, data, delay in entries:
        name_u16 = name.encode("utf-16le")[:40].ljust(40, b"\0")
        entry_blob += struct.pack("<B", entry_size)
        entry_blob += struct.pack("<I", entry_type)
        entry_blob += name_u16
        entry_blob += struct.pack("<III", data_offset, align(len(data)), delay)
        payload += data + b"\0" * (align(len(data)) - len(data))
        data_offset += align(len(data))

    header = bytearray()
    header += struct.pack("<I", 0x544F4F42)  # "BOOT"
    header += struct.pack("<H", header_size)
    header += struct.pack("<I", 0x00000100)
    header += struct.pack("<I", 0x01000000)
    header += struct.pack(
        "<HBBBBB",
        timestamp.year,
        timestamp.month,
        timestamp.day,
        timestamp.hour,
        timestamp.minute,
        timestamp.second,
    )
    header += struct.pack("<I", 0x31313036)
    header += struct.pack("<B", 1) + struct.pack("<I", header_size + 0 * entry_size) + struct.pack("<B", entry_size)
    header += struct.pack("<B", 1) + struct.pack("<I", header_size + 1 * entry_size) + struct.pack("<B", entry_size)
    header += struct.pack("<B", 2) + struct.pack("<I", header_size + 2 * entry_size) + struct.pack("<B", entry_size)
    header += struct.pack("<B", 0) + struct.pack("<B", 3) + b"\0" * entry_size
    assert len(header) == header_size
    body = bytes(header) + bytes(entry_blob) + bytes(payload)
    return body + struct.pack("<I", crc_rockchip(body))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--rkbin-dir",
        type=Path,
        required=True,
        help="Luckfox SDK sysdrv/source/uboot/rkbin/bin/rv11 directory",
    )
    parser.add_argument(
        "--output",
        type=Path,
        default=(
            Path(__file__).resolve().parents[2]
            / "components"
            / "boot"
            / "boot-luckfox-pico-mini"
            / "assets"
            / "rkloader.img"
        ),
    )
    parser.add_argument(
        "--timestamp",
        default="2026-12-20 10:10:58",
        help="RKBOOT header timestamp (default reproduces the checked-in asset)",
    )
    args = parser.parse_args()

    ddr = (args.rkbin_dir / "rv1106_ddr_924MHz_v1.10.bin").read_bytes()
    usbplug = (args.rkbin_dir / "rv1106_usbplug_v1.06.bin").read_bytes()
    spl = (args.rkbin_dir / "rv1106_spl_v1.01.bin").read_bytes()

    def sha256(data: bytes) -> str:
        return hashlib.sha256(data).hexdigest()

    for name, data, expected in (
        ("rv1106_ddr_924MHz_v1.10.bin", ddr, EXPECTED_DDR_SHA256),
        ("rv1106_usbplug_v1.06.bin", usbplug, EXPECTED_USBPLUG_SHA256),
        ("rv1106_spl_v1.01.bin", spl, EXPECTED_SPL_SHA256),
    ):
        actual = sha256(data)
        if actual != expected:
            raise SystemExit(f"{name} sha256 mismatch: {actual} != {expected}")

    timestamp = datetime.strptime(args.timestamp, "%Y-%m-%d %H:%M:%S")
    blob = build_rkloader(ddr, usbplug, spl, timestamp)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(blob)
    digest = sha256(blob)
    print(f"wrote {args.output} ({len(blob)} bytes) sha256={digest}")
    if digest != EXPECTED_OUTPUT_SHA256:
        print(f"note: expected checked-in sha256 {EXPECTED_OUTPUT_SHA256}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
