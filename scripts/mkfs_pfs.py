#!/usr/bin/env python3
"""Create a PavanFS v1 file system in a raw file (a partition image).

This mirrors pfs_format() in kernel/fs/pfs.c byte for byte, so a stick built
on a Windows or Linux host already carries a mounted, empty C: drive.  The
kernel verifies the geometry and the checksum on mount, so a mismatch shows up
immediately instead of silently corrupting a disk.

    python3 scripts/mkfs_pfs.py build/pfs.img 65536      # 32 MiB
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


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 2

    format_image(sys.argv[1], int(sys.argv[2], 0))
    print(f"pfs: {sys.argv[1]}, {int(sys.argv[2], 0)} sectors")
    return 0


if __name__ == "__main__":
    sys.exit(main())
