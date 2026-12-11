# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: MIT
# Date: 2026-12-10

from __future__ import annotations

import struct
from pathlib import Path

SECTOR = 512
BASE_LBA = 114688
BLOCK_SIZE = 4096
BLOCKS = 8192
INODES = 128
INODE_SIZE = 128
INODE_TABLE_BLOCK = 4
ROOT_INODE = 2
ROOT_BLOCK = 8

FILES = [
    ("hello.txt", b"hello from ext2\n", 9),
    ("motd", b"EXT2 mounted at /ext2\n", 10),
    ("data.bin", bytes(range(64)), 11),
]

BIG_NAME = "big.bin"
BIG_SIZE = 100 * 1024
BIG_DIRECT = [12, 13, 14]
BIG_INDIRECT = 15
BIG_DATA_START = 16
BIG_BLOCKS = BIG_SIZE // BLOCK_SIZE
BIG_INDIRECT_COUNT = BIG_BLOCKS - len(BIG_DIRECT)


def _big_data() -> bytes:
    pattern = b"0123456789abcdef"
    return (pattern * ((BIG_SIZE + len(pattern) - 1) // len(pattern)))[:BIG_SIZE]


def _big_inode() -> bytes:
    inode = bytearray(INODE_SIZE)
    struct.pack_into("<H", inode, 0, 0x81A4)
    struct.pack_into("<I", inode, 4, BIG_SIZE)
    struct.pack_into("<H", inode, 26, 1)
    struct.pack_into("<I", inode, 28, (BIG_SIZE + SECTOR - 1) // SECTOR)
    for index, block in enumerate(BIG_DIRECT):
        struct.pack_into("<I", inode, 40 + index * 4, block)
    struct.pack_into("<I", inode, 40 + 12 * 4, BIG_INDIRECT)
    return bytes(inode)



def is_formatted(path: Path, base_lba: int = BASE_LBA) -> bool:
    path = Path(path)
    if not path.exists() or path.stat().st_size < (base_lba * SECTOR + 1024 + 128):
        return False
    with path.open("rb") as handle:
        handle.seek(base_lba * SECTOR + 1024)
        superblock = handle.read(1024)
    if len(superblock) < 1024:
        return False
    return struct.unpack_from("<H", superblock, 56)[0] == 0xEF53


def _inode(mode: int, size: int, block: int, links: int = 1) -> bytes:
    inode = bytearray(INODE_SIZE)
    struct.pack_into("<H", inode, 0, mode)
    struct.pack_into("<I", inode, 4, size)
    struct.pack_into("<H", inode, 26, links)
    struct.pack_into("<I", inode, 28, (size + SECTOR - 1) // SECTOR)
    struct.pack_into("<I", inode, 40, block)
    return bytes(inode)


def _dir_entry(inode: int, name: str, file_type: int, rec_len: int) -> bytes:
    raw = name.encode("ascii")
    entry = bytearray(rec_len)
    struct.pack_into("<I", entry, 0, inode)
    struct.pack_into("<H", entry, 4, rec_len)
    entry[6] = len(raw)
    entry[7] = file_type
    entry[8:8 + len(raw)] = raw
    return bytes(entry)


def _root_dir() -> bytes:
    entries = [
        (ROOT_INODE, ".", 2),
        (ROOT_INODE, "..", 2),
        (3, "hello.txt", 1),
        (4, "motd", 1),
        (5, "data.bin", 1),
        (6, BIG_NAME, 1),
    ]
    data = bytearray(BLOCK_SIZE)
    offset = 0
    for index, (inode, name, file_type) in enumerate(entries):
        length = 8 + len(name)
        rec_len = (length + 3) & ~3
        if index == len(entries) - 1:
            rec_len = BLOCK_SIZE - offset
        data[offset:offset + rec_len] = _dir_entry(inode, name, file_type, rec_len)
        offset += rec_len
    return bytes(data)


def format_disk(path: Path, base_lba: int = BASE_LBA) -> None:
    path = Path(path)
    if not path.exists():
        path.write_bytes(b"")
    required = (base_lba + BLOCKS * (BLOCK_SIZE // SECTOR)) * SECTOR
    with path.open("r+b") as handle:
        handle.seek(0, 2)
        if handle.tell() < required:
            handle.truncate(required)

        used_blocks = BIG_DATA_START + BIG_INDIRECT_COUNT
        free_blocks = BLOCKS - used_blocks
        free_inodes = INODES - 6

        block0 = bytearray(BLOCK_SIZE)
        superblock = memoryview(block0)[1024:2048]
        struct.pack_into("<I", superblock, 0, INODES)
        struct.pack_into("<I", superblock, 4, BLOCKS)
        struct.pack_into("<I", superblock, 8, 0)
        struct.pack_into("<I", superblock, 12, free_blocks)
        struct.pack_into("<I", superblock, 16, free_inodes)
        struct.pack_into("<I", superblock, 20, 0)
        struct.pack_into("<I", superblock, 24, 2)
        struct.pack_into("<I", superblock, 28, 2)
        struct.pack_into("<I", superblock, 32, BLOCKS)
        struct.pack_into("<I", superblock, 36, BLOCKS)
        struct.pack_into("<I", superblock, 40, INODES)
        struct.pack_into("<I", superblock, 44, 0)
        struct.pack_into("<I", superblock, 48, 0)
        struct.pack_into("<H", superblock, 52, 0)
        struct.pack_into("<H", superblock, 54, 0xFFFF)
        struct.pack_into("<H", superblock, 56, 0xEF53)
        struct.pack_into("<H", superblock, 58, 1)
        struct.pack_into("<H", superblock, 60, 1)
        struct.pack_into("<I", superblock, 64, 0)
        struct.pack_into("<I", superblock, 68, 0)
        struct.pack_into("<I", superblock, 72, 0)
        struct.pack_into("<I", superblock, 76, 1)
        struct.pack_into("<H", superblock, 80, 0)
        struct.pack_into("<H", superblock, 82, 0)
        struct.pack_into("<I", superblock, 84, 11)
        struct.pack_into("<H", superblock, 88, INODE_SIZE)
        struct.pack_into("<H", superblock, 90, 0)
        struct.pack_into("<8s", superblock, 120, b"OA-EXT2")
        struct.pack_into("<2s", superblock, 136, b"/\0")

        group = bytearray(BLOCK_SIZE)
        struct.pack_into("<I", group, 0, 2)
        struct.pack_into("<I", group, 4, 3)
        struct.pack_into("<I", group, 8, INODE_TABLE_BLOCK)
        struct.pack_into("<H", group, 12, free_blocks)
        struct.pack_into("<H", group, 14, free_inodes)
        struct.pack_into("<H", group, 16, 1)

        block_bitmap = bytearray(BLOCK_SIZE)
        for bit in range(used_blocks):
            block_bitmap[bit // 8] |= 1 << (bit % 8)

        inode_bitmap = bytearray(BLOCK_SIZE)
        for inode in range(1, 7):
            bit = inode - 1
            inode_bitmap[bit // 8] |= 1 << (bit % 8)

        inode_table = bytearray(INODES * INODE_SIZE)
        inode_table[(ROOT_INODE - 1) * INODE_SIZE:ROOT_INODE * INODE_SIZE] = _inode(
            0x41ED, BLOCK_SIZE, ROOT_BLOCK, 2
        )
        for index, (_name, data, block) in enumerate(FILES):
            inode = index + 3
            inode_table[(inode - 1) * INODE_SIZE:inode * INODE_SIZE] = _inode(
                0x81A4, len(data), block, 1
            )
        inode_table[5 * INODE_SIZE:6 * INODE_SIZE] = _big_inode()

        handle.seek(base_lba * SECTOR)
        handle.write(block0)
        handle.seek((base_lba + 1 * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(group)
        handle.seek((base_lba + 2 * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(block_bitmap)
        handle.seek((base_lba + 3 * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(inode_bitmap)
        handle.seek((base_lba + INODE_TABLE_BLOCK * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(inode_table)
        handle.seek((base_lba + ROOT_BLOCK * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(_root_dir())
        for _name, data, block in FILES:
            handle.seek((base_lba + block * (BLOCK_SIZE // SECTOR)) * SECTOR)
            handle.write(data.ljust(BLOCK_SIZE, b"\0"))

        big = _big_data()
        for index, block in enumerate(BIG_DIRECT):
            handle.seek((base_lba + block * (BLOCK_SIZE // SECTOR)) * SECTOR)
            chunk = big[index * BLOCK_SIZE:(index + 1) * BLOCK_SIZE]
            handle.write(chunk.ljust(BLOCK_SIZE, b"\0"))
        indirect = bytearray(BLOCK_SIZE)
        for index in range(BIG_INDIRECT_COUNT):
            struct.pack_into("<I", indirect, index * 4, BIG_DATA_START + index)
            handle.seek(
                (base_lba + (BIG_DATA_START + index) * (BLOCK_SIZE // SECTOR)) * SECTOR
            )
            offset = (len(BIG_DIRECT) + index) * BLOCK_SIZE
            chunk = big[offset:offset + BLOCK_SIZE]
            handle.write(chunk.ljust(BLOCK_SIZE, b"\0"))
        handle.seek((base_lba + BIG_INDIRECT * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(indirect)
