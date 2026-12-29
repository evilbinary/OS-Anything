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


def read_file(path: Path, name: str) -> bytes:
    """Read a file from an OAFS2 image root directory.

    Accepts guest mount paths such as "/ext2/lvgl-ui.png" (the OAFS2 root is
    mounted at guest /ext2) or plain relative names.
    """
    path = Path(path)
    parts = [p for p in str(name).replace("\\", "/").split("/") if p and p != "."]
    if parts and parts[0] == "ext2":
        parts = parts[1:]
    if not parts or ".." in parts:
        raise RuntimeError(f"invalid OAFS2 path: {name!r}")
    with path.open("rb") as handle:
        handle.seek(BASE_LBA * SECTOR)
        raw_super = handle.read(SUPER.size)
        if len(raw_super) < SUPER.size:
            raise RuntimeError("OAFS2 superblock missing")
        (
            magic,
            version,
            block_size,
            inode_count,
            inode_table_lba,
            inode_table_blocks,
            _bitmap_lba,
            _bitmap_blocks,
            data_start_lba,
            root_inode,
            _reserved,
        ) = SUPER.unpack(raw_super)
        if magic != MAGIC or version != VERSION or block_size != SECTOR:
            raise RuntimeError("OAFS2 superblock invalid")

        def read_inode(ino: int):
            if ino < 0 or ino >= inode_count:
                raise RuntimeError(f"OAFS2 invalid inode: {ino}")
            offset = inode_table_lba * SECTOR + ino * INODE_SIZE
            handle.seek(offset)
            raw = handle.read(INODE_SIZE)
            if len(raw) < INODE_SIZE:
                raise RuntimeError(f"OAFS2 inode unreadable: {ino}")
            used, ftype, _parent, first_block, blocks, size, _rest = INODE.unpack(raw)
            if not used:
                raise RuntimeError(f"OAFS2 inode unused: {ino}")
            return ftype, first_block, blocks, size

        ino = int(root_inode)
        for part in parts:
            ftype, first_block, blocks, _size = read_inode(ino)
            if ftype != TYPE_DIR:
                raise RuntimeError(f"OAFS2 not a directory: {part!r}")
            found = None
            for block in range(blocks):
                handle.seek((first_block + block) * SECTOR)
                raw_dir = handle.read(SECTOR)
                if len(raw_dir) < SECTOR:
                    break
                for slot in range(DIRENTS_PER_BLOCK):
                    start = slot * DIRENT_SIZE
                    raw_entry = raw_dir[start:start + DIRENT_SIZE]
                    if len(raw_entry) < DIRENT_SIZE:
                        break
                    raw_name, entry_ino, entry_type, _r1, _r2 = DIRENT.unpack(raw_entry)
                    if not raw_name.strip(b"\0"):
                        continue
                    entry_name = raw_name.split(b"\0", 1)[0].decode("utf-8", "replace")
                    if entry_name == part:
                        found = (entry_ino, entry_type)
                        break
                if found is not None:
                    break
            if found is None:
                raise RuntimeError(f"OAFS2 path not found: {name!r}")
            ino = int(found[0])

        ftype, first_block, _blocks, size = read_inode(ino)
        if ftype != TYPE_FILE:
            raise RuntimeError(f"OAFS2 not a file: {name!r}")
        if first_block < data_start_lba:
            raise RuntimeError(f"OAFS2 invalid file block: {first_block}")
        handle.seek(first_block * SECTOR)
        data = handle.read(size)
        if len(data) != size:
            raise RuntimeError(f"OAFS2 truncated file: {name!r}")
        return data


def format_disk_sources(path: Path, files) -> int:
    """Rewrite an OA-FS2 image with large source files using streaming I/O.

    ``files`` is a list of ``(name, source_path)`` pairs.  The kernel OAFS2
    reader addresses files linearly by block number, so payloads are copied
    sequentially after the root directory; the on-disk bitmap only tracks the
    first 8 sectors (enough for the default in-memory allocator), while the
    inode block count/size describe the full payload.
    """
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    entries = []
    next_lba = DATA_START_LBA + ROOT_DIR_BLOCKS
    max_bits = BITMAP_BLOCKS * SECTOR * 8
    for name, src in files:
        src = Path(src)
        size = src.stat().st_size
        blocks = _blocks_for(size)
        entries.append((str(name)[:47], src, size, next_lba, blocks))
        next_lba += blocks
    required = next_lba * SECTOR
    handle = path.open("r+b") if path.exists() else path.open("w+b")
    with handle:
        handle.seek(0, 2)
        if handle.tell() < required:
            handle.truncate(required)
        inode_table = bytearray(INODE_TABLE_BLOCKS * SECTOR)
        root = INODE.pack(
            1, TYPE_DIR, 0, DATA_START_LBA, ROOT_DIR_BLOCKS,
            ROOT_DIR_BLOCKS * SECTOR, b"\0" * 104
        )
        inode_table[0:INODE_SIZE] = root
        dir_block = bytearray(ROOT_DIR_BLOCKS * SECTOR)
        for index, (name, _src, size, first_lba, blocks) in enumerate(entries):
            raw_name = name.encode("utf-8")[:47]
            entry = DIRENT.pack(raw_name, index + 1, TYPE_FILE, 0, 0)
            dir_block[index * DIRENT_SIZE:(index + 1) * DIRENT_SIZE] = entry
            inode = INODE.pack(
                1, TYPE_FILE, 0, first_lba, blocks, size, b"\0" * 104
            )
            offset = (index + 1) * INODE_SIZE
            inode_table[offset:offset + INODE_SIZE] = inode
        bitmap = bytearray(BITMAP_BLOCKS * SECTOR)
        for bit in range(ROOT_DIR_BLOCKS):
            _set_bit(bitmap, bit)
        for _name, _src, _size, first_lba, blocks in entries:
            start = first_lba - DATA_START_LBA
            for bit in range(start, min(start + blocks, max_bits)):
                _set_bit(bitmap, bit)
        handle.seek(INODE_TABLE_LBA * SECTOR)
        handle.write(inode_table)
        handle.seek(BITMAP_LBA * SECTOR)
        handle.write(bitmap)
        handle.seek(DATA_START_LBA * SECTOR)
        handle.write(dir_block)
        for _name, src, size, first_lba, blocks in entries:
            handle.seek(first_lba * SECTOR)
            remaining = size
            with src.open("rb") as inp:
                while remaining > 0:
                    chunk = inp.read(min(1 << 20, remaining))
                    if not chunk:
                        break
                    handle.write(chunk)
                    remaining -= len(chunk)
            pad = blocks * SECTOR - size
            if pad:
                handle.write(b"\0" * pad)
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
    return required
