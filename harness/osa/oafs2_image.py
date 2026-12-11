# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import struct
from pathlib import Path

SECTOR = 512
BASE_LBA = 2048
INODE_TABLE_LBA = BASE_LBA + 1
INODE_TABLE_BLOCKS = 16
INODE_COUNT = 64
BITMAP_LBA = BASE_LBA + 17
BITMAP_BLOCKS = 8
DATA_START_LBA = BASE_LBA + 32
ROOT_DIR_BLOCKS = 4
INODE_SIZE = 128
DIRENT_SIZE = 64
DIRENTS_PER_BLOCK = SECTOR // DIRENT_SIZE

SUPER = struct.Struct("<8s9I468s")
INODE = struct.Struct("<6I104s")
DIRENT = struct.Struct("<48s4I")

MAGIC = b"OAFS2\0\0\0"
VERSION = 3
TYPE_FILE = 1
TYPE_DIR = 2

DEFAULT_FILES = [
    ("hello.txt", b"hello from oafs2\n"),
    ("motd", b"OA-FS v2 mounted at /mnt\n"),
    ("data.bin", bytes(range(64))),
]


def _blocks_for(size: int) -> int:
    return (size + SECTOR - 1) // SECTOR


def _set_bit(bitmap: bytearray, bit: int) -> None:
    bitmap[bit // 8] |= 1 << (bit % 8)


def is_formatted(path: Path) -> bool:
    path = Path(path)
    if not path.exists() or path.stat().st_size < (BASE_LBA + 1) * SECTOR:
        return False
    with path.open("rb") as handle:
        handle.seek(BASE_LBA * SECTOR)
        header = handle.read(12)
    if len(header) < 12 or header[0:8] != MAGIC:
        return False
    return struct.unpack("<I", header[8:12])[0] == VERSION


def format_disk(path: Path, files=None) -> None:
    files = list(files or DEFAULT_FILES)
    path = Path(path)
    if not path.exists():
        path.write_bytes(b"")

    next_lba = DATA_START_LBA + ROOT_DIR_BLOCKS
    file_blocks = []
    for name, data in files:
        blocks = _blocks_for(len(data))
        file_blocks.append((name, data, next_lba, blocks))
        next_lba += blocks

    required = next_lba * SECTOR
    with path.open("r+b") as handle:
        handle.seek(0, 2)
        if handle.tell() < required:
            handle.truncate(required)

        inode_table = bytearray(INODE_TABLE_BLOCKS * SECTOR)
        root = INODE.pack(
            1, TYPE_DIR, 0, DATA_START_LBA, ROOT_DIR_BLOCKS, ROOT_DIR_BLOCKS * SECTOR, b"\0" * 104
        )
        inode_table[0:INODE_SIZE] = root

        dir_block = bytearray(ROOT_DIR_BLOCKS * SECTOR)
        for index, (name, data, first_lba, blocks) in enumerate(file_blocks):
            raw_name = name.encode("utf-8")[:47]
            entry = DIRENT.pack(raw_name, index + 1, TYPE_FILE, 0, 0)
            dir_block[index * DIRENT_SIZE:(index + 1) * DIRENT_SIZE] = entry
            inode = INODE.pack(1, TYPE_FILE, 0, first_lba, blocks, len(data), b"\0" * 104)
            offset = (index + 1) * INODE_SIZE
            inode_table[offset:offset + INODE_SIZE] = inode

        bitmap = bytearray(BITMAP_BLOCKS * SECTOR)
        for bit in range(ROOT_DIR_BLOCKS):
            _set_bit(bitmap, bit)
        for _name, _data, first_lba, blocks in file_blocks:
            for bit in range(first_lba - DATA_START_LBA, first_lba - DATA_START_LBA + blocks):
                _set_bit(bitmap, bit)

        handle.seek(INODE_TABLE_LBA * SECTOR)
        handle.write(inode_table)
        handle.seek(BITMAP_LBA * SECTOR)
        handle.write(bitmap)
        handle.seek(DATA_START_LBA * SECTOR)
        handle.write(dir_block)
        for _name, data, first_lba, blocks in file_blocks:
            handle.seek(first_lba * SECTOR)
            padded = data + b"\0" * (blocks * SECTOR - len(data))
            handle.write(padded)

        superblock = SUPER.pack(
            MAGIC,
            VERSION,
            SECTOR,
            INODE_COUNT,
            INODE_TABLE_LBA,
            INODE_TABLE_BLOCKS,
            BITMAP_LBA,
            BITMAP_BLOCKS,
            DATA_START_LBA,
            0,
            b"\0" * 468,
        )
        handle.seek(BASE_LBA * SECTOR)
        handle.write(superblock)
