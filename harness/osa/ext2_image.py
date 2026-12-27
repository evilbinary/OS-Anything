# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import struct
from pathlib import Path

SECTOR = 512
BASE_LBA = 114688
BLOCK_SIZE = 4096
BLOCKS = 8192
INODES = 512
INODE_SIZE = 128
INODE_TABLE_BLOCK = 4
ROOT_INODE = 2
ROOT_BLOCK = 20

FILES = [
    ("hello.txt", b"hello from ext2\n", 21),
    ("motd", b"EXT2 mounted at /ext2\n", 22),
    ("data.bin", bytes(range(64)), 23),
]

BIG_NAME = "big.bin"
BIG_SIZE = 100 * 1024
BIG_DIRECT = [24, 25, 26]
BIG_INDIRECT = 27
BIG_DATA_START = 28
BIG_BLOCKS = BIG_SIZE // BLOCK_SIZE
BIG_INDIRECT_COUNT = BIG_BLOCKS - len(BIG_DIRECT)

BIN_INODE = 7
BIN_BLOCK = BIG_DATA_START + BIG_INDIRECT_COUNT
ETC_INODE = 8
ETC_BLOCK = BIN_BLOCK + 1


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
    if struct.unpack_from("<H", superblock, 56)[0] != 0xEF53:
        return False
    return struct.unpack_from("<I", superblock, 0)[0] >= INODES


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


def _align4(value: int) -> int:
    return (value + 3) & ~3


def _read_at(handle, offset: int, size: int) -> bytes:
    handle.seek(offset)
    data = handle.read(size)
    if len(data) != size:
        raise RuntimeError(f"short read at {offset}: {len(data)}/{size}")
    return data


def _write_at(handle, offset: int, data: bytes) -> None:
    handle.seek(offset)
    handle.write(data)


def _build_dir_data(entries: list[tuple[int, str, int]]) -> bytes:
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


def _install_file(handle, base_lba: int, name: str, data: bytes,
                  parent: str = "", mode: int | None = None) -> None:
    """Install a file at an arbitrary nested path inside the ext2 image.

    Intermediate directories are created on demand; existing files are
    replaced.  ``parent`` is kept for source compatibility and may be "" or a
    slash-separated directory path.
    """
    parts = [part for part in parent.replace("\\", "/").split("/") if part]
    parts.extend(part for part in name.replace("\\", "/").split("/") if part)
    if not parts or any(part in (".", "..") for part in parts):
        raise RuntimeError(f"invalid ext2 path: {parent}/{name!r}")
    leaf = parts[-1]
    parent_parts = parts[:-1]
    if len(leaf.encode("ascii", "strict")) > 255:
        raise RuntimeError(f"invalid ext2 file name: {leaf!r}")
    for part in parent_parts:
        if len(part.encode("ascii", "strict")) > 255:
            raise RuntimeError(f"invalid ext2 directory name: {part!r}")

    super_off = base_lba * SECTOR + 1024
    superblock = bytearray(_read_at(handle, super_off, 1024))
    if struct.unpack_from("<H", superblock, 56)[0] != 0xEF53:
        raise RuntimeError("ext2 superblock missing")

    block_size = 1024 << struct.unpack_from("<I", superblock, 24)[0]
    blocks_count = struct.unpack_from("<I", superblock, 4)[0]
    inodes_count = struct.unpack_from("<I", superblock, 0)[0]
    first_data_block = struct.unpack_from("<I", superblock, 20)[0]
    inodes_per_group = struct.unpack_from("<I", superblock, 40)[0]
    inode_size = struct.unpack_from("<H", superblock, 88)[0] or INODE_SIZE
    first_ino = struct.unpack_from("<I", superblock, 84)[0] or 11

    gd_block = first_data_block + 1
    gd_off = base_lba * SECTOR + gd_block * block_size
    group = bytearray(_read_at(handle, gd_off, block_size))
    block_bitmap_block = struct.unpack_from("<I", group, 0)[0]
    inode_bitmap_block = struct.unpack_from("<I", group, 4)[0]
    inode_table_block = struct.unpack_from("<I", group, 8)[0]

    def disk_block(block: int) -> int:
        return base_lba * SECTOR + block * block_size

    block_bitmap = bytearray(_read_at(handle, disk_block(block_bitmap_block), block_size))
    inode_bitmap = bytearray(_read_at(handle, disk_block(inode_bitmap_block), block_size))

    def inode_offset(ino: int) -> int:
        return disk_block(inode_table_block) + (ino - 1) * inode_size

    def read_inode(ino: int) -> bytearray:
        return bytearray(_read_at(handle, inode_offset(ino), inode_size))

    def write_inode(ino: int, inode: bytes) -> None:
        _write_at(handle, inode_offset(ino), inode)

    allocated_blocks = 0
    freed_blocks = 0
    allocated_inodes = 0

    def alloc_block() -> int:
        nonlocal allocated_blocks
        for bit in range(blocks_count):
            if not (block_bitmap[bit // 8] & (1 << (bit % 8))):
                block_bitmap[bit // 8] |= 1 << (bit % 8)
                allocated_blocks += 1
                return bit
        raise RuntimeError("ext2: no free block")

    def alloc_inode() -> int:
        nonlocal allocated_inodes
        for bit in range(first_ino - 1, inodes_count):
            if not (inode_bitmap[bit // 8] & (1 << (bit % 8))):
                inode_bitmap[bit // 8] |= 1 << (bit % 8)
                allocated_inodes += 1
                return bit + 1
        raise RuntimeError("ext2: no free inode")

    def inode_data_block(ino: int) -> int:
        inode = read_inode(ino)
        return struct.unpack_from("<I", inode, 40)[0]

    def dir_lookup(dir_ino: int, target: str) -> int:
        block = inode_data_block(dir_ino)
        if not block:
            return 0
        block_data = _read_at(handle, disk_block(block), block_size)
        target_bytes = target.encode("ascii")
        offset = 0
        while offset + 8 <= block_size:
            ino = struct.unpack_from("<I", block_data, offset)[0]
            rec_len = struct.unpack_from("<H", block_data, offset + 4)[0]
            name_len = block_data[offset + 6]
            if rec_len < 8:
                break
            if ino != 0 and block_data[offset + 8:offset + 8 + name_len] == target_bytes:
                return ino
            offset += rec_len
        return 0

    def dir_add(dir_ino: int, child_ino: int, target: str, file_type: int) -> None:
        block = inode_data_block(dir_ino)
        if not block:
            raise RuntimeError("ext2: directory has no data block")
        parent_data = bytearray(_read_at(handle, disk_block(block), block_size))
        needed = _align4(8 + len(target))
        slot_offset = -1
        slot_rec_len = 0
        slot_actual = 0
        offset = 0
        while offset + 8 <= block_size:
            entry_ino = struct.unpack_from("<I", parent_data, offset)[0]
            rec_len = struct.unpack_from("<H", parent_data, offset + 4)[0]
            name_len = parent_data[offset + 6]
            if rec_len == 0:
                break
            if (entry_ino != 0 and
                    parent_data[offset + 8:offset + 8 + name_len] == target.encode("ascii")):
                return
            actual = _align4(8 + name_len) if name_len else 8
            if slot_offset < 0 and actual <= rec_len and rec_len >= actual + needed:
                slot_offset = offset
                slot_rec_len = rec_len
                slot_actual = actual
            offset += rec_len
        if slot_offset < 0:
            raise RuntimeError("ext2: directory has no space")
        struct.pack_into("<H", parent_data, slot_offset + 4, slot_actual)
        new_offset = slot_offset + slot_actual
        remaining = slot_rec_len - slot_actual
        parent_data[new_offset:new_offset + remaining] = _dir_entry(
            child_ino, target, file_type, remaining
        )
        _write_at(handle, disk_block(block), bytes(parent_data))

    def ensure_dir(dir_parts: list[str]) -> int:
        parent_ino = ROOT_INODE
        for part in dir_parts:
            existing = dir_lookup(parent_ino, part)
            if existing:
                parent_ino = existing
                continue
            dir_ino = alloc_inode()
            dir_block = alloc_block()
            _write_at(
                handle,
                disk_block(dir_block),
                _build_dir_data([
                    (dir_ino, ".", 2),
                    (parent_ino, "..", 2),
                ]),
            )
            inode = bytearray(inode_size)
            struct.pack_into("<H", inode, 0, 0x41ED)
            struct.pack_into("<I", inode, 4, block_size)
            struct.pack_into("<H", inode, 26, 2)
            struct.pack_into("<I", inode, 28, block_size // SECTOR)
            struct.pack_into("<I", inode, 40, dir_block)
            write_inode(dir_ino, bytes(inode))
            dir_add(parent_ino, dir_ino, part, 2)
            parent_ino = dir_ino
        return parent_ino

    parent_inode = ensure_dir(parent_parts)
    existing_ino = dir_lookup(parent_inode, leaf)
    if existing_ino:
        ino = existing_ino
        inode = read_inode(ino)
        if mode is not None:
            struct.pack_into("<H", inode, 0, mode)
        for index in range(12):
            block = struct.unpack_from("<I", inode, 40 + index * 4)[0]
            if block:
                block_bitmap[block // 8] &= ~(1 << (block % 8))
                freed_blocks += 1
        indirect = struct.unpack_from("<I", inode, 40 + 12 * 4)[0]
        if indirect:
            indirect_data = _read_at(handle, disk_block(indirect), block_size)
            for index in range(block_size // 4):
                block = struct.unpack_from("<I", indirect_data, index * 4)[0]
                if block:
                    block_bitmap[block // 8] &= ~(1 << (block % 8))
                    freed_blocks += 1
            block_bitmap[indirect // 8] &= ~(1 << (indirect % 8))
            freed_blocks += 1
        double = struct.unpack_from("<I", inode, 40 + 13 * 4)[0]
        if double:
            double_data = _read_at(handle, disk_block(double), block_size)
            for index in range(block_size // 4):
                outer = struct.unpack_from("<I", double_data, index * 4)[0]
                if not outer:
                    continue
                outer_data = _read_at(handle, disk_block(outer), block_size)
                for j in range(block_size // 4):
                    block = struct.unpack_from("<I", outer_data, j * 4)[0]
                    if block:
                        block_bitmap[block // 8] &= ~(1 << (block % 8))
                        freed_blocks += 1
                block_bitmap[outer // 8] &= ~(1 << (outer % 8))
                freed_blocks += 1
            block_bitmap[double // 8] &= ~(1 << (double % 8))
            freed_blocks += 1
    else:
        ino = alloc_inode()
        inode = bytearray(inode_size)
        struct.pack_into("<H", inode, 0,
                         0x81A4 if mode is None else mode)
        struct.pack_into("<H", inode, 26, 1)

    blocks = [data[i:i + block_size] for i in range(0, len(data), block_size)]
    per_block = block_size // 4
    allocated: list[int] = []
    for chunk in blocks:
        block = alloc_block()
        allocated.append(block)
        _write_at(handle, disk_block(block), chunk.ljust(block_size, b"\0"))

    for index in range(15):
        struct.pack_into("<I", inode, 40 + index * 4, 0)
    for index, block in enumerate(allocated[:12]):
        struct.pack_into("<I", inode, 40 + index * 4, block)

    single_count = min(max(len(allocated) - 12, 0), per_block)
    double_count = max(len(allocated) - 12 - single_count, 0)
    if double_count > per_block * per_block:
        raise RuntimeError("ext2: file too large for double indirect")
    metadata_blocks = 0

    if single_count:
        indirect_block = alloc_block()
        indirect = bytearray(block_size)
        for index, block in enumerate(allocated[12:12 + single_count]):
            struct.pack_into("<I", indirect, index * 4, block)
        _write_at(handle, disk_block(indirect_block), bytes(indirect))
        struct.pack_into("<I", inode, 40 + 12 * 4, indirect_block)
        metadata_blocks += 1

    if double_count:
        double_block = alloc_block()
        double_data = bytearray(block_size)
        data_index = 12 + single_count
        outer_count = (double_count + per_block - 1) // per_block
        for outer_index in range(outer_count):
            outer_block = alloc_block()
            outer_data = bytearray(block_size)
            remaining = min(per_block, double_count - outer_index * per_block)
            for index in range(remaining):
                struct.pack_into("<I", outer_data, index * 4, allocated[data_index])
                data_index += 1
            _write_at(handle, disk_block(outer_block), bytes(outer_data))
            struct.pack_into("<I", double_data, outer_index * 4, outer_block)
            metadata_blocks += 1
        _write_at(handle, disk_block(double_block), bytes(double_data))
        struct.pack_into("<I", inode, 40 + 13 * 4, double_block)
        metadata_blocks += 1

    struct.pack_into("<I", inode, 4, len(data))
    struct.pack_into(
        "<I",
        inode,
        28,
        (len(allocated) + metadata_blocks) * (block_size // SECTOR),
    )
    write_inode(ino, bytes(inode))
    if not existing_ino:
        dir_add(parent_inode, ino, leaf, 1)

    free_blocks = struct.unpack_from("<I", superblock, 12)[0]
    free_inodes = struct.unpack_from("<I", superblock, 16)[0]
    free_blocks = free_blocks + freed_blocks - allocated_blocks
    free_inodes -= allocated_inodes
    struct.pack_into("<I", superblock, 12, free_blocks)
    struct.pack_into("<I", superblock, 16, free_inodes)
    struct.pack_into("<H", group, 12, free_blocks)
    struct.pack_into("<H", group, 14, free_inodes)

    _write_at(handle, disk_block(block_bitmap_block), bytes(block_bitmap))
    _write_at(handle, disk_block(inode_bitmap_block), bytes(inode_bitmap))
    _write_at(handle, gd_off, bytes(group))
    _write_at(handle, super_off, bytes(superblock))


def install_file(path: Path, name: str, data: bytes,
                 base_lba: int = BASE_LBA, mode: int | None = None) -> None:
    path = Path(path)
    with path.open("r+b") as handle:
        _install_file(handle, base_lba, name, data, "", mode=mode)


def _root_dir() -> bytes:
    entries = [
        (ROOT_INODE, ".", 2),
        (ROOT_INODE, "..", 2),
        (BIN_INODE, "bin", 2),
        (ETC_INODE, "etc", 2),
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


def _bin_dir() -> bytes:
    entries = [
        (BIN_INODE, ".", 2),
        (ROOT_INODE, "..", 2),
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


def _etc_dir() -> bytes:
    entries = [
        (ETC_INODE, ".", 2),
        (ROOT_INODE, "..", 2),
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

        used_blocks = ETC_BLOCK + 1
        free_blocks = BLOCKS - used_blocks
        free_inodes = INODES - 8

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
        for inode in range(1, 9):
            bit = inode - 1
            inode_bitmap[bit // 8] |= 1 << (bit % 8)

        inode_table = bytearray(INODES * INODE_SIZE)
        inode_table[(ROOT_INODE - 1) * INODE_SIZE:ROOT_INODE * INODE_SIZE] = _inode(
            0x41ED, BLOCK_SIZE, ROOT_BLOCK, 2
        )
        inode_table[(BIN_INODE - 1) * INODE_SIZE:BIN_INODE * INODE_SIZE] = _inode(
            0x41ED, BLOCK_SIZE, BIN_BLOCK, 2
        )
        inode_table[(ETC_INODE - 1) * INODE_SIZE:ETC_INODE * INODE_SIZE] = _inode(
            0x41ED, BLOCK_SIZE, ETC_BLOCK, 2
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
        handle.seek((base_lba + BIN_BLOCK * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(_bin_dir())
        handle.seek((base_lba + ETC_BLOCK * (BLOCK_SIZE // SECTOR)) * SECTOR)
        handle.write(_etc_dir())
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


def read_file(path: Path, name: str, base_lba: int = BASE_LBA) -> bytes:
    """Read a file from an ext2 filesystem image at base_lba.

    Accepts guest mount paths such as "/ext2/lvgl-ui.png" (the ext2 partition
    root corresponds to the guest "/ext2" mount) or plain relative names.
    """
    path = Path(path)
    parts = [p for p in str(name).replace("\\", "/").split("/") if p and p != "."]
    if parts and parts[0] == "ext2":
        parts = parts[1:]
    if not parts or ".." in parts:
        raise RuntimeError(f"invalid ext2 path: {name!r}")
    base_off = int(base_lba) * SECTOR
    with path.open("rb") as handle:
        superblock = _read_at(handle, base_off + 1024, 1024)
        if struct.unpack_from("<H", superblock, 56)[0] != 0xEF53:
            raise RuntimeError("ext2 superblock missing")
        inodes_count = struct.unpack_from("<I", superblock, 0)[0]
        first_data_block = struct.unpack_from("<I", superblock, 20)[0]
        block_size = 1024 << struct.unpack_from("<I", superblock, 24)[0]
        inodes_per_group = struct.unpack_from("<I", superblock, 40)[0] or inodes_count
        inode_size = struct.unpack_from("<H", superblock, 88)[0] or INODE_SIZE
        if block_size <= 0 or inode_size < INODE_SIZE:
            raise RuntimeError("ext2 invalid geometry")

        def block_offset(block: int) -> int:
            return base_off + block * block_size

        def read_block(block: int) -> bytes:
            if block <= 0:
                return b""
            return _read_at(handle, block_offset(block), block_size)

        def read_inode(ino: int) -> bytes:
            if ino <= 0 or ino > inodes_count:
                raise RuntimeError(f"ext2 invalid inode: {ino}")
            group = (ino - 1) // inodes_per_group
            index = (ino - 1) % inodes_per_group
            gd_block = first_data_block + 1 + group
            gd = _read_at(handle, block_offset(gd_block), block_size)
            inode_table = struct.unpack_from("<I", gd, 8)[0]
            offset = block_offset(inode_table) + index * inode_size
            return _read_at(handle, offset, inode_size)

        def inode_size_bytes(inode: bytes) -> int:
            return struct.unpack_from("<I", inode, 4)[0]

        def inode_block_pointers(inode: bytes) -> list[int]:
            return [struct.unpack_from("<I", inode, 40 + i * 4)[0] for i in range(15)]

        def read_inode_data(inode: bytes) -> bytes:
            size = inode_size_bytes(inode)
            if size == 0:
                return b""
            ptrs = inode_block_pointers(inode)
            ppb = block_size // 4
            blocks: list[int] = []
            for i in range(12):
                blocks.append(ptrs[i] if i < 12 else 0)
            if ptrs[12]:
                data = read_block(ptrs[12])
                for i in range(ppb):
                    blocks.append(struct.unpack_from("<I", data, i * 4)[0])
            if ptrs[13]:
                outer = read_block(ptrs[13])
                for i in range(ppb):
                    inner_ptr = struct.unpack_from("<I", outer, i * 4)[0]
                    if not inner_ptr:
                        continue
                    inner = read_block(inner_ptr)
                    for j in range(ppb):
                        blocks.append(struct.unpack_from("<I", inner, j * 4)[0])
            if ptrs[14]:
                outer = read_block(ptrs[14])
                for i in range(ppb):
                    mid_ptr = struct.unpack_from("<I", outer, i * 4)[0]
                    if not mid_ptr:
                        continue
                    mid = read_block(mid_ptr)
                    for j in range(ppb):
                        inner_ptr = struct.unpack_from("<I", mid, j * 4)[0]
                        if not inner_ptr:
                            continue
                        inner = read_block(inner_ptr)
                        for k in range(ppb):
                            blocks.append(struct.unpack_from("<I", inner, k * 4)[0])
            out = bytearray()
            remaining = size
            for block in blocks:
                if remaining <= 0:
                    break
                if block <= 0:
                    chunk = bytes(block_size)
                else:
                    chunk = read_block(block)
                take = min(remaining, len(chunk))
                out.extend(chunk[:take])
                remaining -= take
            if remaining > 0:
                raise RuntimeError("ext2 file data truncated")
            return bytes(out)

        def dir_lookup(dir_inode: bytes, target: str) -> int:
            data = read_inode_data(dir_inode)
            offset = 0
            target_bytes = target.encode("utf-8")
            while offset + 8 <= len(data):
                ino = struct.unpack_from("<I", data, offset)[0]
                rec_len = struct.unpack_from("<H", data, offset + 4)[0]
                name_len = data[offset + 6]
                if rec_len < 8:
                    break
                if ino != 0 and data[offset + 8:offset + 8 + name_len] == target_bytes:
                    return ino
                offset += rec_len
            return 0

        inode = read_inode(ROOT_INODE)
        for component in parts:
            child = dir_lookup(inode, component)
            if child == 0:
                raise FileNotFoundError(f"ext2 file not found: /{'/'.join(parts)}")
            inode = read_inode(child)
        return read_inode_data(inode)
