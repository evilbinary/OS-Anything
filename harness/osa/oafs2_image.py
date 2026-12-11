# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: MIT
# Date: 2026-12-10

from __future__ import annotations

import struct
from pathlib import Path

SECTOR = 512
BASE_LBA = 2048
INODE_TABLE_LBA = BASE_LBA + 1
INODE_TABLE_BLOCKS = 16
INODE_COUNT = 64
DATA_START_LBA = BASE_LBA + 32
INODE_SIZE = 128
DIRENT_SIZE = 64
DIRENTS_PER_BLOCK = SECTOR // DIRENT_SIZE

SUPER = struct.Struct("<8s7I476s")
INODE = struct.Struct("<6I104s")
DIRENT = struct.Struct("<48s4I")

MAGIC = b"OAFS2\0\0\0"
VERSION = 2
TYPE_FILE = 1
TYPE_DIR = 2

DEFAULT_FILES = [
    ("hello.txt", b"hello from oafs2\n"),
    ("motd", b"OA-FS v2 mounted at /mnt\n"),
    ("data.bin", bytes(range(64))),
]


def _blocks_for(size: int) -> int:
    return (size + SECTOR - 1) // SECTOR


def format_disk(path: Path, files=None) -> None:
    files = list(files or DEFAULT_FILES)
    path = Path(path)
    if not path.exists():
        path.write_bytes(b"")

    next_lba = DATA_START_LBA + 1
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
        root = INODE.pack(1, TYPE_DIR, 0, DATA_START_LBA, 1, SECTOR, b"\0" * 104)
        inode_table[0:INODE_SIZE] = root

        dir_block = bytearray(SECTOR)
        for index, (name, data, first_lba, blocks) in enumerate(file_blocks):
            raw_name = name.encode("utf-8")[:47]
            entry = DIRENT.pack(raw_name, index + 1, TYPE_FILE, 0, 0)
            dir_block[index * DIRENT_SIZE:(index + 1) * DIRENT_SIZE] = entry
            inode = INODE.pack(1, TYPE_FILE, 0, first_lba, blocks, len(data), b"\0" * 104)
            offset = (index + 1) * INODE_SIZE
            inode_table[offset:offset + INODE_SIZE] = inode

        handle.seek(INODE_TABLE_LBA * SECTOR)
        handle.write(inode_table)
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
            DATA_START_LBA,
            0,
            b"\0" * 476,
        )
        handle.seek(BASE_LBA * SECTOR)
        handle.write(superblock)
