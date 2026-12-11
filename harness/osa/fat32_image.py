# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import struct
from pathlib import Path

SECTOR = 512
BASE_LBA = 16384
TOTAL_SECTORS = 48 * 1024 * 1024 // SECTOR
RESERVED_SECTORS = 32
NUM_FATS = 2
SECTORS_PER_CLUSTER = 1
FAT_SECTORS = 768
DATA_START = RESERVED_SECTORS + NUM_FATS * FAT_SECTORS
ROOT_CLUSTER = 2

FILES = [
    ("HELLO   ", "TXT", 3, b"hello from fat32\n", None),
    ("MOTD    ", "TXT", 4, b"FAT32 mounted at /fat\n", None),
    ("DATA    ", "BIN", 5, bytes(range(64)), None),
    ("LONGFI~1", "TXT", 6, b"hello from long fat32 name\n", "Long File Name.txt"),
]


def _short_name(name: str, ext: str) -> tuple[bytes, bytes]:
    return name.encode("ascii")[:8].ljust(8, b" "), ext.encode("ascii")[:3].ljust(3, b" ")


def _dirent(name: bytes, ext: bytes, cluster: int, size: int) -> bytes:
    entry = bytearray(32)
    entry[0:8] = name
    entry[8:11] = ext
    entry[11] = 0x20
    entry[26:28] = struct.pack("<H", cluster)
    entry[28:32] = struct.pack("<I", size)
    return bytes(entry)


def _lfn_checksum(name: bytes, ext: bytes) -> int:
    total = 0
    for byte in name + ext:
        total = (((total & 1) << 7) + (total >> 1) + byte) & 0xFF
    return total


def _lfn_entries(long_name: str, name: bytes, ext: bytes) -> list[bytes]:
    encoded = long_name.encode("utf-16le")
    units = [int.from_bytes(encoded[i:i + 2], "little") for i in range(0, len(encoded), 2)]
    units.append(0)
    while len(units) % 13:
        units.append(0xFFFF)
    checksum = _lfn_checksum(name, ext)
    chunks = [units[i:i + 13] for i in range(0, len(units), 13)]
    entries = []
    for index in range(len(chunks), 0, -1):
        chunk = chunks[index - 1]
        entry = bytearray(32)
        entry[0] = index | (0x40 if index == len(chunks) else 0)
        entry[1:11] = struct.pack("<5H", *chunk[0:5])
        entry[11] = 0x0F
        entry[13] = checksum
        entry[14:26] = struct.pack("<6H", *chunk[5:11])
        entry[28:32] = struct.pack("<2H", *chunk[11:13])
        entries.append(bytes(entry))
    return entries


def is_formatted(path: Path, base_lba: int = BASE_LBA) -> bool:
    path = Path(path)
    if not path.exists() or path.stat().st_size < (base_lba + 1) * SECTOR:
        return False
    with path.open("rb") as handle:
        handle.seek(base_lba * SECTOR)
        boot = handle.read(512)
    return (
        len(boot) >= 512
        and boot[82:90] == b"FAT32   "
        and boot[510:512] == b"\x55\xaa"
    )


def _boot_sector() -> bytes:
    boot = bytearray(SECTOR)
    boot[0:3] = b"\xeb\x58\x90"
    boot[3:11] = b"MSWIN4.1"
    struct.pack_into("<H", boot, 11, SECTOR)
    boot[13] = SECTORS_PER_CLUSTER
    struct.pack_into("<H", boot, 14, RESERVED_SECTORS)
    boot[16] = NUM_FATS
    struct.pack_into("<H", boot, 17, 0)
    struct.pack_into("<H", boot, 19, 0)
    boot[21] = 0xF8
    struct.pack_into("<H", boot, 22, 0)
    struct.pack_into("<H", boot, 24, 63)
    struct.pack_into("<H", boot, 26, 255)
    struct.pack_into("<I", boot, 28, 0)
    struct.pack_into("<I", boot, 32, TOTAL_SECTORS)
    struct.pack_into("<I", boot, 36, FAT_SECTORS)
    struct.pack_into("<H", boot, 40, 0)
    struct.pack_into("<H", boot, 42, 0)
    struct.pack_into("<I", boot, 44, ROOT_CLUSTER)
    struct.pack_into("<H", boot, 48, 1)
    struct.pack_into("<H", boot, 50, 6)
    boot[64] = 0x80
    boot[66] = 0x29
    struct.pack_into("<I", boot, 67, 0x4F414641)
    boot[71:82] = b"OA FAT32   "
    boot[82:90] = b"FAT32   "
    boot[510:512] = b"\x55\xaa"
    return bytes(boot)


def _fsinfo_sector() -> bytes:
    info = bytearray(SECTOR)
    struct.pack_into("<I", info, 0, 0x41615252)
    struct.pack_into("<I", info, 484, 0x61417272)
    struct.pack_into("<I", info, 488, 0xFFFFFFFF)
    struct.pack_into("<I", info, 492, 0xFFFFFFFF)
    struct.pack_into("<I", info, 508, 0xAA550000)
    return bytes(info)


def format_disk(path: Path, base_lba: int = BASE_LBA) -> None:
    path = Path(path)
    if not path.exists():
        path.write_bytes(b"")
    required = (base_lba + TOTAL_SECTORS) * SECTOR
    with path.open("r+b") as handle:
        handle.seek(0, 2)
        if handle.tell() < required:
            handle.truncate(required)

        fat = bytearray(FAT_SECTORS * SECTOR)
        struct.pack_into("<I", fat, 0, 0x0FFFFFF8)
        struct.pack_into("<I", fat, 4, 0x0FFFFFFF)
        struct.pack_into("<I", fat, ROOT_CLUSTER * 4, 0x0FFFFFFF)
        for _name, _ext, cluster, _data, _long in FILES:
            struct.pack_into("<I", fat, cluster * 4, 0x0FFFFFFF)

        root = bytearray(SECTOR)
        position = 0
        for name, ext, cluster, data, long_name in FILES:
            raw_name, raw_ext = _short_name(name, ext)
            if long_name:
                for entry in _lfn_entries(long_name, raw_name, raw_ext):
                    root[position * 32:(position + 1) * 32] = entry
                    position += 1
            root[position * 32:(position + 1) * 32] = _dirent(
                raw_name, raw_ext, cluster, len(data)
            )
            position += 1
        root[position * 32] = 0x00

        data_start = base_lba + DATA_START
        for _name, _ext, cluster, data, _long in FILES:
            handle.seek((data_start + cluster - 2) * SECTOR)
            handle.write(data.ljust(SECTOR, b"\0"))

        handle.seek((base_lba + RESERVED_SECTORS) * SECTOR)
        handle.write(fat)
        handle.seek((base_lba + RESERVED_SECTORS + FAT_SECTORS) * SECTOR)
        handle.write(fat)
        handle.seek((data_start + ROOT_CLUSTER - 2) * SECTOR)
        handle.write(root)
        handle.seek(base_lba * SECTOR)
        handle.write(_boot_sector())
        handle.seek((base_lba + 1) * SECTOR)
        handle.write(_fsinfo_sector())
        handle.seek((base_lba + 6) * SECTOR)
        handle.write(_boot_sector())
