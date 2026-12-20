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
    entry[20:22] = struct.pack("<H", (cluster >> 16) & 0xFFFF)
    entry[26:28] = struct.pack("<H", cluster & 0xFFFF)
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


def _cluster_lba(cluster: int, base_lba: int = BASE_LBA) -> int:
    return base_lba + DATA_START + (cluster - 2) * SECTORS_PER_CLUSTER


def _fat_get(fat: bytearray, cluster: int) -> int:
    return struct.unpack_from("<I", fat, cluster * 4)[0] & 0x0FFFFFFF


def _fat_set(fat: bytearray, cluster: int, value: int) -> None:
    old = struct.unpack_from("<I", fat, cluster * 4)[0]
    struct.pack_into("<I", fat, cluster * 4,
                     (old & 0xF0000000) | (value & 0x0FFFFFFF))


def _cluster_from_dirent(entry: bytes) -> int:
    low = struct.unpack_from("<H", entry, 26)[0]
    high = struct.unpack_from("<H", entry, 20)[0]
    return low | (high << 16)


def _free_chain(fat: bytearray, cluster: int) -> None:
    limit = len(fat) // 4
    seen: set[int] = set()
    while 2 <= cluster < min(limit, 0x0FFFFFF8) and cluster not in seen:
        seen.add(cluster)
        nxt = _fat_get(fat, cluster)
        _fat_set(fat, cluster, 0)
        if nxt < 2 or nxt >= 0x0FFFFFF8:
            break
        cluster = nxt


def _split_short_name(filename: str) -> tuple[str, bytes, bytes]:
    leaf = filename.replace("\\", "/").rsplit("/", 1)[-1]
    stem, _dot, ext = leaf.partition(".")
    raw_name, raw_ext = _short_name(stem.upper(), ext.upper())
    return leaf, raw_name, raw_ext


def install_file(path: Path, filename: str, data: bytes,
                 base_lba: int = BASE_LBA) -> None:
    """Create or replace a root-directory file in the OA FAT32 image.

    Existing short-name entries (and their LFN slots) are dropped and their
    clusters returned to the FAT before the new cluster chain is allocated.
    The OA layout uses one 512-byte root cluster with room for extra files.
    """
    path = Path(path)
    data = bytes(data)
    leaf, raw_name, raw_ext = _split_short_name(filename)
    short_key = raw_name + raw_ext
    with path.open("r+b") as handle:
        handle.seek((base_lba + RESERVED_SECTORS) * SECTOR)
        fat = bytearray(handle.read(FAT_SECTORS * SECTOR))
        if len(fat) != FAT_SECTORS * SECTOR:
            raise ValueError("FAT32 image is truncated")
        root_lba = _cluster_lba(ROOT_CLUSTER, base_lba)
        handle.seek(root_lba * SECTOR)
        root = bytearray(handle.read(SECTOR))
        if len(root) != SECTOR:
            raise ValueError("FAT32 root directory is truncated")

        max_entries = SECTOR // 32
        entries: list[bytes] = []
        pending_lfn: list[bytes] = []
        for index in range(max_entries):
            entry = bytes(root[index * 32:(index + 1) * 32])
            if entry[0] == 0x00:
                break
            if entry[0] == 0xE5:
                pending_lfn = []
                continue
            if entry[11] == 0x0F:
                pending_lfn.append(entry)
                continue
            if entry[0:11] == short_key:
                _free_chain(fat, _cluster_from_dirent(entry))
            else:
                if pending_lfn:
                    entries.extend(pending_lfn)
                entries.append(entry)
            pending_lfn = []

        cluster_count = (len(data) + SECTOR - 1) // SECTOR
        clusters: list[int] = []
        cluster_limit = min(len(fat) // 4, 0x0FFFFFF8)
        if cluster_count:
            for candidate in range(3, cluster_limit):
                if _fat_get(fat, candidate) == 0:
                    clusters.append(candidate)
                    if len(clusters) == cluster_count:
                        break
        if len(clusters) != cluster_count:
            raise ValueError("FAT32 image has no free clusters for " + leaf)
        for position, cluster in enumerate(clusters):
            nxt = clusters[position + 1] if position + 1 < len(clusters) \
                else 0x0FFFFFFF
            _fat_set(fat, cluster, nxt)

        short_display = raw_name.decode("ascii").rstrip()
        short_ext = raw_ext.decode("ascii").rstrip()
        if short_ext:
            short_display += "." + short_ext
        if leaf != short_display:
            entries.extend(_lfn_entries(leaf, raw_name, raw_ext))
        first_cluster = clusters[0] if clusters else 0
        entries.append(_dirent(raw_name, raw_ext, first_cluster, len(data)))
        if len(entries) > max_entries:
            raise ValueError("FAT32 root directory is full")

        new_root = bytearray(SECTOR)
        for position, entry in enumerate(entries):
            new_root[position * 32:(position + 1) * 32] = entry
        for position, cluster in enumerate(clusters):
            chunk = data[position * SECTOR:(position + 1) * SECTOR]
            handle.seek(_cluster_lba(cluster, base_lba) * SECTOR)
            handle.write(chunk.ljust(SECTOR, b"\0"))
        handle.seek(root_lba * SECTOR)
        handle.write(new_root)
        for copy in range(NUM_FATS):
            handle.seek((base_lba + RESERVED_SECTORS +
                         copy * FAT_SECTORS) * SECTOR)
            handle.write(fat)
