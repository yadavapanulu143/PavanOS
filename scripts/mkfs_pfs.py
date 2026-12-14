#!/usr/bin/env python3
"""Create a PavanFS v1 file system in a raw file (a partition image).

This mirrors pfs_format() in kernel/fs/pfs.c byte for byte, so a stick built
on a Windows or Linux host already carries a mounted, empty C: drive.  The
kernel verifies the geometry and the checksum on mount, so a mismatch shows up
immediately instead of silently corrupting a disk.

    python3 scripts/mkfs_pfs.py build/pfs.img 65536      # 32 MiB
    python3 scripts/mkfs_pfs.py build/pfs.img 32768 ELFHELLO.ELF=build/elf/elfhello.elf

The optional NAME=HOST arguments add files to the root directory, which lets
the QEMU tests exercise EXEC with a real executable file.
"""

from __future__ import annotations

import os
import struct
import sys

SECTOR = 512

MAGIC = b"PAVANFS1"
VERSION = 1

INODE_COUNT = 128
INODE_BITMAP_LBA = 1
BLOCK_BITMAP_LBA = 2
BLOCK_BITMAP_SECTORS = 8
INODE_TABLE_LBA = 10
INODE_TABLE_SECTORS = 16
DATA_LBA = 26
ROOT_INODE = 0

TYPE_FILE = 1
TYPE_DIR = 2
INODE_SIZE = 64
DIRECT_BLOCKS = 13

MIN_SECTORS = DATA_LBA + 16
MAX_DATA_BLOCKS = BLOCK_BITMAP_SECTORS * SECTOR * 8
MAX_SECTORS = DATA_LBA + MAX_DATA_BLOCKS


def superblock(total_sectors: int) -> bytes:
    fields = struct.pack(
        "<8s11I",
        MAGIC,
        VERSION,
        SECTOR,
        total_sectors,
        INODE_COUNT,
        INODE_BITMAP_LBA,
        BLOCK_BITMAP_LBA,
        BLOCK_BITMAP_SECTORS,
        INODE_TABLE_LBA,
        INODE_TABLE_SECTORS,
        DATA_LBA,
        ROOT_INODE,
    )
    checksum = sum(fields) & 0xFFFFFFFF
    return (fields + struct.pack("<I", checksum)).ljust(SECTOR, b"\x00")


def format_image(path: str, sectors: int) -> None:
    if sectors < MIN_SECTORS:
        raise SystemExit(f"{sectors} sectors is too small (minimum {MIN_SECTORS})")

    if sectors > MAX_SECTORS:
        raise SystemExit(f"{sectors} sectors is too large (maximum {MAX_SECTORS})")

    with open(path, "r+b" if os.path.exists(path) else "wb") as image:
        image.truncate(sectors * SECTOR)
        image.seek(0)
        image.write(superblock(sectors))
        image.write(b"\x00" * SECTOR)  # LBA 1, inode bitmap (patched below)
        image.write(b"\x00" * (BLOCK_BITMAP_SECTORS * SECTOR))
        image.write(b"\x00" * (INODE_TABLE_SECTORS * SECTOR))

        # Root inode: a directory with no blocks yet.
        image.seek(INODE_TABLE_LBA * SECTOR)
        root = struct.pack("<B3xI13II", TYPE_DIR, 0, *([0] * DIRECT_BLOCKS), 0)
        assert len(root) == INODE_SIZE
        image.write(root)

        # Inode 0 is in use.
        image.seek(INODE_BITMAP_LBA * SECTOR)
        image.write(b"\x01")


def read_inode(image, ino: int) -> tuple[int, int, list[int], int]:
    image.seek(INODE_TABLE_LBA * SECTOR + ino * INODE_SIZE)
    return struct.unpack("<B3xI13II", image.read(INODE_SIZE))


def write_inode(image, ino: int, node: tuple[int, int, list[int], int]) -> None:
    image.seek(INODE_TABLE_LBA * SECTOR + ino * INODE_SIZE)
    image.write(struct.pack("<B3xI13II", *node))


def add_files(path: str, sectors: int, files: list[tuple[str, bytes]]) -> None:
    data_blocks = sectors - DATA_LBA

    with open(path, "r+b") as image:
        image.seek(INODE_BITMAP_LBA * SECTOR)
        inode_bitmap = bytearray(image.read(SECTOR))
        image.seek(BLOCK_BITMAP_LBA * SECTOR)
        block_bitmap = bytearray(image.read(BLOCK_BITMAP_SECTORS * SECTOR))

        root = read_inode(image, ROOT_INODE)
        root_blocks = list(root[2:2 + DIRECT_BLOCKS])
        root_size = root[1]
        next_inode = 1
        next_block = 0

        def alloc_inode() -> int:
            nonlocal next_inode
            while next_inode < INODE_COUNT:
                ino = next_inode
                next_inode += 1
                if (inode_bitmap[ino >> 3] & (1 << (ino & 7))) == 0:
                    inode_bitmap[ino >> 3] |= 1 << (ino & 7)
                    return ino
            raise SystemExit("pfs: out of inodes")

        def alloc_block() -> int:
            nonlocal next_block
            while next_block < data_blocks:
                index = next_block
                next_block += 1
                if (block_bitmap[index >> 3] & (1 << (index & 7))) == 0:
                    block_bitmap[index >> 3] |= 1 << (index & 7)
                    return index
            raise SystemExit("pfs: out of data blocks")

        for name, content in files:
            if not name or "\\" in name or len(name) > 28:
                raise SystemExit(f"pfs: invalid file name {name!r}")
            if len(content) > DIRECT_BLOCKS * SECTOR:
                raise SystemExit(f"pfs: {name} is too large for PavanFS")

            ino = alloc_inode()
            blocks = []

            for offset in range(0, len(content), SECTOR):
                index = alloc_block()
                blocks.append(DATA_LBA + index)
                chunk = content[offset:offset + SECTOR]
                image.seek((DATA_LBA + index) * SECTOR)
                image.write(chunk.ljust(SECTOR, b"\x00"))

            node = (TYPE_FILE, len(content), *blocks,
                    *([0] * (DIRECT_BLOCKS - len(blocks))), 0)
            write_inode(image, ino, node)

            # Find a free root directory slot, adding one block if needed.
            dir_blocks = root_size // SECTOR
            entry = struct.pack("<I28s", ino, name.upper().encode("ascii"))
            placed = False

            for b in range(dir_blocks):
                lba = root_blocks[b]
                image.seek(lba * SECTOR)
                sector = bytearray(image.read(SECTOR))

                for e in range(SECTOR // 32):
                    if sector[e * 32 + 4] == 0:
                        sector[e * 32:(e + 1) * 32] = entry
                        image.seek(lba * SECTOR)
                        image.write(sector)
                        placed = True
                        break

                if placed:
                    break

            if not placed:
                if dir_blocks >= DIRECT_BLOCKS:
                    raise SystemExit("pfs: root directory is full")

                lba = DATA_LBA + alloc_block()
                sector = bytearray(SECTOR)
                sector[0:32] = entry
                image.seek(lba * SECTOR)
                image.write(sector)
                root_blocks[dir_blocks] = lba
                root_size += SECTOR

        image.seek(INODE_BITMAP_LBA * SECTOR)
        image.write(inode_bitmap)
        image.seek(BLOCK_BITMAP_LBA * SECTOR)
        image.write(block_bitmap)
        write_inode(image, ROOT_INODE,
                    (TYPE_DIR, root_size, *root_blocks, 0))


def main() -> int:
    if len(sys.argv) < 3:
        print(__doc__)
        return 2

    path = sys.argv[1]
    sectors = int(sys.argv[2], 0)
    format_image(path, sectors)

    files = []
    for spec in sys.argv[3:]:
        if "=" not in spec:
            raise SystemExit(f"pfs: expected NAME=HOST, got {spec!r}")
        name, source = spec.split("=", 1)
        with open(source, "rb") as handle:
            files.append((name, handle.read()))

    if files:
        add_files(path, sectors, files)

    print(f"pfs: {path}, {sectors} sectors, {len(files)} file(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
